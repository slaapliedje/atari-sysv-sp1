/*
 * tmandel - a Mandelbrot zoom on the ATW800/2, drawn together by the
 * card's transputers and the 68030.
 *
 *   TMANDEL.PRG [-c] [-t] [-l]  -c: the 68030 does not help
 *                               -t: the transputers do not help
 *                               -l: log each frame to TMANDEL.LOG
 *
 * Every worker draws whole rows, handed out in a scattered order so the
 * picture fills in evenly:
 *   - the FPGA's T425 computes a row and writes it straight into the
 *     card's video memory (the host only sends it seven words);
 *   - a T800 in TRAM slot 1 ("+T" cards) sends its rows back over the
 *     C011 link and the host copies them to the screen;
 *   - the 68030 computes rows itself between servicing the links.
 * All three use the same 8.24 fixed-point arithmetic (mandel.tas,
 * fixed.c), so the picture is the same whoever draws a row. The palette
 * cycles all the while. The TT's own screen shows who drew how much.
 *
 * Keys: Space pause/continue the tour, + / - zoom, arrows move,
 * C / T toggle the 68030 / the transputers, R restart, Q or Esc quit.
 *
 * The card is set to 640x480 at 8 bits per pixel; under a TOS that uses
 * the card as its screen (XVDI), restart afterwards.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <osbind.h>
#include <mint/cookie.h>
#include "tlink.h"
#include "fixed.h"
#include "mandel.h"

#define W	640
#define H	480
#define MAXW	2048

/* the card's FPGA registers, offsets from the top 0x1000 of the window */
#define OFF_LUT		0x1FF000UL
#define OFF_VTG		0x1FF800UL
#define R_CTRL		0x00
#define R_HFP		0x02
#define R_HSY		0x04
#define R_HBP		0x06
#define R_HDI		0x08
#define R_VFP		0x0A
#define R_VSY		0x0C
#define R_VBP		0x0E
#define R_VDI		0x10
#define R_PLLFB		0x12
#define R_PLLID		0x14
#define R_PLLOD		0x16
#define R_VMLO		0x18
#define R_VMHI		0x1A
#define R_MEM		0x1E

#define T425_VRAM	0x80600000UL	/* the card's video memory, as the T425 sees it */

static atwcard card;
static volatile unsigned short *vtg, *lut;
static unsigned char *vram;

/* ---- the screen ---- */

/* The card's PLL: out = 27 MHz * fb / id, five times the pixel clock;
 * od keeps out * od in 400-1200 MHz (Programmer's Manual, as Xatw). */
static int pll(long khz, int *fb, int *id, int *od)
{
	long want = 5L * khz, err, best = -1;
	int f, i, o;

	for (i = 1; i <= 9; i++)
		for (f = 1; f <= 64; f++) {
			err = 27000L * f / i - want;
			if (err < 0)
				err = -err;
			if (best < 0 || err < best) {
				best = err;
				*fb = f;
				*id = i;
			}
		}
	want = 27000L * *fb / *id;
	*od = 0;
	for (o = 2; o <= 16; o *= 2)
		if (want * o >= 400000L && want * o <= 1200000L)
			*od = o;
	return *od != 0;
}

static void set_mode(void)
{
	int fb, id, od;

	pll(25175, &fb, &id, &od);		/* VESA 640x480 60 Hz */
#define VR(r)	vtg[(r) / 2]
	VR(R_CTRL) = 0;
	VR(R_MEM) = 1;				/* the 2 MB layout */
	VR(R_PLLFB) = fb - 1;
	VR(R_PLLID) = id - 1;
	VR(R_PLLOD) = od - 1;
	VR(R_HFP) = 16;  VR(R_HSY) = 96; VR(R_HBP) = 48; VR(R_HDI) = W;
	VR(R_VFP) = 10;  VR(R_VSY) = 2;  VR(R_VBP) = 33; VR(R_VDI) = H;
	VR(R_VMLO) = 0;
	VR(R_VMHI) = 0;
	VR(R_CTRL) = 0x19;			/* on, negative syncs, latch PLL, 8 bpp LUT */
}

static unsigned short rgb565(int r, int g, int b)
{
	return (unsigned short)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

/* 255 colours round a smooth loop (index 0 stays black: inside the set) */
static unsigned short pal[255];

static void make_palette(void)
{
	int i, t, r, g, b;

	for (i = 0; i < 255; i++) {
		t = i * 6 * 256 / 255;		/* 0..1535: six ramps */
		r = g = b = 0;
		switch (t >> 8) {
		case 0: r = 255; g = t & 255; b = 0; break;
		case 1: r = 255 - (t & 255); g = 255; break;
		case 2: g = 255; b = t & 255; break;
		case 3: g = 255 - (t & 255); b = 255; break;
		case 4: r = t & 255; b = 255; break;
		default: r = 255; b = 255 - (t & 255); break;
		}
		/* a darker, deeper band every other ramp */
		if ((i / 32) & 1) {
			r = r * 3 / 5;
			g = g * 3 / 5;
			b = b * 3 / 5;
		}
		pal[i] = rgb565(r, g, b);
	}
}

static int pal_shift;

static void show_palette(void)
{
	int i, j = pal_shift;

	lut[0] = 0;
	for (i = 1; i < 256; i++) {
		lut[i] = pal[j];
		if (++j == 255)
			j = 0;
	}
}

/* ---- the view ---- */

static long cx_mid, cy_mid, step;	/* 8.24; step = one pixel */
static int maxiter;
static int level;

/* the tour's target: deep in the seahorse valley */
#define TOUR_X	(-0.743643887 * FX_ONE)
#define TOUR_Y	(0.131825904 * FX_ONE)

static void view_reset(void)
{
	cx_mid = (long)(-0.6 * FX_ONE);
	cy_mid = 0;
	step = (long)(3.2 * FX_ONE / W);
	level = 0;
	maxiter = 64;
}

static void view_zoom(int in)
{
	if (in) {
		if (step < 48)			/* 8.24 runs out of bits */
			return;
		step = step * 2 / 3;
		level++;
	} else {
		if (step > (long)(4.0 * FX_ONE / W))
			return;
		step = step * 3 / 2;
		if (level > 0)
			level--;
	}
	maxiter = 64 + 24 * level;
	if (maxiter > 1500)
		maxiter = 1500;
}

/* ---- the workers ---- */

enum { W_CPU, W_T425, W_TRAM, NW };

typedef struct {
	const char *name;
	int on;				/* present and allowed */
	int busy, row, got;		/* a row in hand, bytes back so far */
	long rows, ms;			/* this frame: rows drawn, busy time */
	long start;
	tlink *l;
	int direct;			/* writes the video memory itself */
} worker;

static worker wk[NW];
static int cpu_ok;			/* a 68020 or better */
static unsigned char rowbuf[MAXW];
static short order[H];			/* the rows in drawing order */
static int next_row, rows_done;

static void make_order(void)
{
	int i, n = 0, b, r;

	for (i = 0; i < 512; i++) {
		for (r = 0, b = 0; b < 9; b++)		/* bit-reverse 9 bits */
			if (i & (1 << b))
				r |= 1 << (8 - b);
		if (r < H)
			order[n++] = r;
	}
}

static long row_cx0(void) { return cx_mid - step * (W / 2); }
static long row_cy(int y) { return cy_mid - step * (y - H / 2); }

static int send_task(worker *w, int y)
{
	tlink *l = w->l;

	if (tl_putword(l, (unsigned long)row_cx0()) || tl_putword(l, (unsigned long)row_cy(y))
	    || tl_putword(l, (unsigned long)step) || tl_putword(l, W)
	    || tl_putword(l, (unsigned long)maxiter)
	    || tl_putword(l, w->direct ? T425_VRAM + (unsigned long)y * W : 0)
	    || tl_putword(l, 0))
		return -1;
	return 0;
}

/* The 68030's row, a slice at a time so the links never wait long. */
static int cpu_x;
#define CPU_SLICE	16

static void cpu_step(worker *w)
{
	int n;

	if (!w->busy) {
		if (next_row >= H)
			return;
		w->row = order[next_row++];
		w->busy = 1;
		w->start = tl_ms();
		cpu_x = 0;
	}
	n = W - cpu_x < CPU_SLICE ? W - cpu_x : CPU_SLICE;
	fx_pixels(row_cx0() + step * cpu_x, row_cy(w->row), step, n, maxiter,
	    vram + (long)w->row * W + cpu_x);
	cpu_x += n;
	if (cpu_x == W) {
		w->busy = 0;
		w->rows++;
		w->ms += tl_ms() - w->start;
		rows_done++;
	}
}

static void link_step(worker *w)
{
	if (!w->busy) {
		if (next_row < H)
			w->row = order[next_row++];
		else if (wk[W_CPU].busy && cpu_x < W / 2) {
			/* the rows have run out: take over the 68030's (much
			 * slower) row rather than wait for it; the pixels it has
			 * already written are the same ones */
			w->row = wk[W_CPU].row;
			wk[W_CPU].busy = 0;
		} else
			return;
		w->got = 0;
		w->start = tl_ms();
		if (send_task(w, w->row)) {
			printf("\r\n%s stopped answering; carrying on without it.\r\n", w->name);
			w->on = 0;
			next_row--;
			order[next_row] = w->row;
			return;
		}
		w->busy = 1;
		return;
	}
	if (w->direct) {
		if (!tl_canget(w->l))
			return;
		(void)tl_getnow(w->l);
	} else {
		while (w->got < W && tl_canget(w->l))
			rowbuf[w->got++] = tl_getnow(w->l);
		if (w->got < W)
			return;
		memcpy(vram + (long)w->row * W, rowbuf, W);
	}
	w->busy = 0;
	w->rows++;
	w->ms += tl_ms() - w->start;
	rows_done++;
}

/* ---- the program ---- */

static FILE *logf;			/* -l: TMANDEL.LOG, a line per frame */

static void status_line(long ms, int finished)
{
	int i;

	printf("\r level %2d  iter %4d  %3d%%  %3ld.%ld s ", level, maxiter,
	    rows_done * 100 / H, ms / 1000, ms / 100 % 10);
	for (i = 0; i < NW; i++)
		if (wk[i].on || wk[i].rows)
			printf(" %s %3ld", wk[i].name, wk[i].rows);
	printf(finished ? "  \r\n" : "  ");
	fflush(stdout);
	if (finished && logf) {
		fprintf(logf, "level %d iter %d %ld ms:", level, maxiter, ms);
		for (i = 0; i < NW; i++)
			if (wk[i].rows)
				fprintf(logf, " %s %ld rows (%ld ms busy)", wk[i].name, wk[i].rows, wk[i].ms);
		fprintf(logf, "\n");
		fflush(logf);
	}
}

static int key(void)
{
	long k;

	if (!Cconis())
		return 0;
	k = Crawcin();
	switch ((k >> 16) & 0xFF) {		/* scan codes for the arrows */
	case 0x48: return 'U';
	case 0x50: return 'D';
	case 0x4B: return 'L';
	case 0x4D: return 'R';
	}
	return (int)(k & 0xFF);
}

#ifndef ALLOW_CPU
#define ALLOW_CPU 1
#endif
#ifndef ALLOW_TP
#define ALLOW_TP 1
#endif
static int allow_cpu = ALLOW_CPU, allow_tp = ALLOW_TP;

static void set_workers(void)
{
	wk[W_CPU].on = cpu_ok && allow_cpu;
	wk[W_T425].on = wk[W_T425].l && allow_tp;
	wk[W_TRAM].on = wk[W_TRAM].l && allow_tp;
	if (!wk[W_CPU].on && !wk[W_T425].on && !wk[W_TRAM].on)
		wk[cpu_ok ? W_CPU : W_T425].on = 1;
}

static int run(void)
{
	int touring = 1, i, k, finished;
	long t0, tpal, tstat, tdone = 0;

	view_reset();
	for (;;) {
		/* one frame */
		set_workers();
		for (i = 0; i < NW; i++) {
			wk[i].busy = 0;
			wk[i].rows = wk[i].ms = 0;
		}
		next_row = rows_done = 0;
		t0 = tpal = tstat = tl_ms();
		finished = 0;
		printf("\r\n");
		for (;;) {
			if (rows_done == H && !finished) {
				finished = 1;
				tdone = tl_ms();
				status_line(tdone - t0, 1);
			}
			if (!finished) {
				if (wk[W_T425].on)
					link_step(&wk[W_T425]);
				if (wk[W_TRAM].on)
					link_step(&wk[W_TRAM]);
				if (wk[W_CPU].on)
					cpu_step(&wk[W_CPU]);
			}
			if (tl_ms() - tpal >= 40) {
				tpal = tl_ms();
				if (++pal_shift == 255)
					pal_shift = 0;
				show_palette();
			}
			if (!finished && tl_ms() - tstat >= 500) {
				tstat = tl_ms();
				status_line(tstat - t0, 0);
			}
			if ((k = key()) != 0) {
				if (k == 'q' || k == 'Q' || k == 27)
					goto quit;
				/* a key during a frame: let the transputers finish their row */
				for (i = W_T425; i <= W_TRAM; i++)
					while (wk[i].on && wk[i].busy && !finished) {
						next_row = H;
						link_step(&wk[i]);
					}
				switch (k) {
				case ' ': touring = !touring; break;
				case '+': case '=': view_zoom(1); touring = 0; break;
				case '-': view_zoom(0); touring = 0; break;
				case 'U': cy_mid += step * 64; touring = 0; break;
				case 'D': cy_mid -= step * 64; touring = 0; break;
				case 'L': cx_mid -= step * 64; touring = 0; break;
				case 'R': cx_mid += step * 64; touring = 0; break;
				case 'c': case 'C': allow_cpu = !allow_cpu; break;
				case 't': case 'T': allow_tp = !allow_tp; break;
				case 'r': view_reset(); touring = 1; break;
				default: continue;
				}
				break;
			}
			if (finished && touring && tl_ms() - tdone > 1500) {
				/* drift towards the target as we zoom */
				cx_mid += (long)((TOUR_X - cx_mid) / 3);
				cy_mid += (long)((TOUR_Y - cy_mid) / 3);
				if (step < 64)
					view_reset();
				else
					view_zoom(1);
				break;
			}
		}
	}
quit:
	return 0;
}

static long main_super(void)
{
	long cpu = 0;
	int i;

	if (atw_find(&card)) {
		printf("No ATW800/2 found (a TT or Mega STE with the card).\r\n");
		return 1;
	}
	vram = (unsigned char *)card.base;
	lut = (volatile unsigned short *)(card.base + OFF_LUT);
	vtg = (volatile unsigned short *)(card.base + OFF_VTG);
	printf("ATW800/2 at %08lx.\r\n", card.base);

	if (Getcookie(C__CPU, &cpu) != C_FOUND)
		cpu = 0;
	cpu_ok = cpu >= 20;
	wk[W_CPU].name = cpu == 20 ? "68020" : cpu == 40 ? "68040" : cpu == 60 ? "68060" : "68030";
	wk[W_T425].name = "T425";
	wk[W_T425].direct = 1;
	wk[W_TRAM].name = "TRAM";

	printf("FPGA T425: ");
	if (tl_alive(&card.fpga) && tl_boot(&card.fpga, mandel_boot) == 0) {
		wk[W_T425].l = &card.fpga;
		printf("running the worker.\r\n");
	} else
		printf("not answering.\r\n");
	if (card.c011.r) {
		printf("TRAM slot 1: ");
		if (tl_alive(&card.c011) && tl_boot(&card.c011, mandel_boot) == 0) {
			wk[W_TRAM].l = &card.c011;
			printf("running the worker.\r\n");
		} else
			printf("not answering.\r\n");
	}
	if (!cpu_ok)
		printf("The CPU is a 68000: the transputers draw alone.\r\n");
	if (!wk[W_T425].l && !wk[W_TRAM].l && !cpu_ok)
		return 1;

	make_order();
	make_palette();
	memset(vram, 0, (long)W * H);
	set_mode();
	show_palette();
	printf("Space pause  +/- zoom  arrows move  C/T 68030/transputers  R restart  Q quit\r\n");
	run();
	for (i = W_T425; i <= W_TRAM; i++)
		if (wk[i].l)
			tl_reset(wk[i].l);	/* stop the workers */
	printf("\r\n");
	return 0;
}

int main(int argc, char **argv)
{
	long r;
	int i;

#ifdef LOG
	logf = fopen("C:\\TMANDEL.LOG", "a");	/* test builds: --auto takes no arguments */
#endif
	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-c"))
			allow_cpu = 0;
		else if (!strcmp(argv[i], "-t"))
			allow_tp = 0;
		else if (!strcmp(argv[i], "-l"))
			logf = fopen("TMANDEL.LOG", "a");
	}
	printf("\033E tmandel - transputers and the 68030 draw a Mandelbrot zoom\r\n\r\n");
	{
		long ssp = Super(0L);		/* our own stack is big enough */

		r = main_super();
		SuperToUser((void *)ssp);
	}
	if (r) {
		printf("Press a key.\r\n");
		Cnecin();
	}
	return (int)r;
}
