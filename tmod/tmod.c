/*
 * tmod - a ProTracker MOD player for Atari System V (/dev/audio, the TT's
 * 8-bit DMA sound; driver-snd).
 *
 *	tmod [-r rate] [-m] [-s sep] [-l] [-q] [-b] [-o out.wav] [file.mod | -]
 *
 *	-r rate	 6258, 12517, 25033 (default) or 50066 Hz; per song: a busy
 *		 8-channel module may want 12517 on a TT
 *	-m	 mono
 *	-s sep	 stereo separation 0..100 (default 70; 100 = the Amiga's hard
 *		 left/right; taken to the nearest of 100, 75, 50 and 25)
 *	-l	 loop: play the song again from where it loops, until ^C
 *	-q	 quiet: no position line
 *	-o file	 write a WAV file instead of playing (the host build's only
 *		 output: for checking against other players)
 *	-b	 benchmark: mix the whole song, send it nowhere, and print the
 *		 CPU time it took against the song's length
 *	-	 read the module from standard input (ufetch URL | tmod -)
 *
 * Reads 4-channel M.K./M!K!/FLT4/4CHN modules, 6CHN/8CHN/FLT8/OKTA/CD81
 * and 15-sample Soundtracker files, and plays ProTracker 2's effects.
 * Integer arithmetic only per sample (the 68030 has no time for floating
 * point at 25 kHz). C89 for ASV's gcc 2.7.2, and no long long: its
 * optimiser miscompiles 64-bit code.
 *
 * Part of the Atari System V service pack (sp1): GPL version 2, see
 * ../LICENSE.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/ioctl.h>
#include <sys/times.h>
#ifdef TMOD_ASV
#include "../driver-snd/snd.h"
#include <sys/procset.h>
#include <sys/priocntl.h>
#include <sys/rtpriocntl.h>

/* SVR4's real-time class for the mixer: the kernel then runs it before
 * any time-sharing program whenever it has a buffer to fill, and it
 * spends the rest of its time waiting on /dev/audio, so it cannot take
 * the machine. Without it a busy X (a screen saver, say) starves the
 * mixer and the sound chops. Needs root; otherwise nothing changes. */
static int realtime(void)
{
	pcinfo_t pi;
	pcparms_t pp;
	rtparms_t *rp = (rtparms_t *)pp.pc_clparms;

	strcpy(pi.pc_clname, "RT");
	if (priocntl(0, 0, PC_GETCID, (caddr_t)&pi) < 0)
		return 0;
	pp.pc_cid = pi.pc_cid;
	rp->rt_pri = 10;
	rp->rt_tqsecs = 0;
	rp->rt_tqnsecs = RT_TQDEF;
	return priocntl(P_PID, P_MYID, PC_SETPARMS, (caddr_t)&pp) >= 0;
}
#endif

#define MAXCH		8
#define MAXSMP		31
#define PAULA		3546895L	/* the PAL Amiga's clock / 2 */
#define MAXTICK		4096		/* samples a tick, at most (50066 Hz, 32 BPM: 3911) */

typedef struct {
	char	name[23];
	signed char *data;
	long	len, lstart, llen;	/* bytes; llen > 2: it loops */
	int	ft;			/* -8..7 */
	int	vol;
} Sample;

typedef struct {
	/* the row's */
	int	note, smp, fx, arg;
	/* what plays */
	Sample	*s;
	long	pos;			/* byte in the sample */
	unsigned frac;			/* 16-bit fraction */
	long	step;			/* 16.16 */
	int	on;
	int	period, vol;		/* what the effects work on */
	int	outper, outvol;		/* this tick's (vibrato, tremolo, arpeggio) */
	int	ft;
	/* effect memory */
	int	portaspd, portatarget;
	int	vibspd, vibdep, vibpos, vibwave;
	int	trespd, tredep, trepos, trewave;
	long	offset;
	int	looprow, loopcnt;
	int	delaynote;		/* EDx: the row's note waits until tick x */
} Chan;

static Sample	smp[MAXSMP + 1];
static unsigned char *mod;		/* the whole file */
static long	modlen;
static unsigned char *pat;		/* pattern data */
static int	nsmp, nch, songlen, restart, npat, flt8;
static unsigned char order[128];
static char	title[21];
static Chan	ch[MAXCH];
static int	speed = 6, bpm = 125, tick, row, ord;
static int	nextrow, nextord, jump;	/* a row's B/D effects */
static int	patdelay, patdelaycnt;
static int	rate = 25033, stereo = 1, sep = 70, loop, quiet, bench;
static long	benchsamples;
static long	tickfrac;		/* the fraction of a sample per tick, in 1/(bpm*2) */
static unsigned char visited[128][8];	/* rows played, to find where the song ends */
static volatile int stop;

/* ProTracker's periods for finetune 0, C-1..B-3 */
static const short ptper[36] = {
	856, 808, 762, 720, 678, 640, 604, 570, 538, 508, 480, 453,
	428, 404, 381, 360, 339, 320, 302, 285, 269, 254, 240, 226,
	214, 202, 190, 180, 170, 160, 151, 143, 135, 127, 120, 113
};
static short pertab[16][36];		/* by finetune (0..7, then -8..-1 as 8..15) */

static const unsigned char sine[32] = {
	0, 24, 49, 74, 97, 120, 141, 161, 180, 197, 212, 224, 235, 244, 250, 253,
	255, 253, 250, 244, 235, 224, 212, 197, 180, 161, 141, 120, 97, 74, 49, 24
};

static void die(const char *m)
{
	fprintf(stderr, "tmod: %s\n", m);
	exit(1);
}

/* the periods for finetunes 1/8 semitone apart: 2^(-ft/96) in 16.16,
 * ft 0..7 then -8..-1 (no floating point: ASV's soft-float helpers are
 * not in its libgcc). Rounded as ProTracker's table (within 1). */
static const long ftmul[16] = {
	65536, 65065, 64596, 64132, 63670, 63212, 62757, 62306, 69433, 68933, 68438, 67945, 67456, 66971, 66489, 66011
};

static void mkpertab(void)
{
	int f, n;

	for (f = 0; f < 16; f++)
		for (n = 0; n < 36; n++)
			pertab[f][n] = (short)((ptper[n] * ftmul[f] + 32768L) >> 16);
}

/* the note (0..35) nearest a period, as ProTracker finds it; -1 if none */
static int pernote(int p)
{
	int n, best = -1, bd = 100000;

	for (n = 0; n < 36; n++) {
		int d = ptper[n] - p;
		if (d < 0)
			d = -d;
		if (d < bd) {
			bd = d;
			best = n;
		}
	}
	return best;
}

static int finetuned(int period, int ft)
{
	int n = pernote(period);

	return n < 0 ? period : pertab[ft & 15][n];
}

static unsigned rd16(const unsigned char *p)
{
	return (unsigned)p[0] << 8 | p[1];
}

static void load(FILE *f)
{
	long cap = 65536, n, off;
	int i, maxp;
	char sig[5];

	mod = (unsigned char *)malloc(cap);
	modlen = 0;
	while (mod && (n = (long)fread(mod + modlen, 1, (size_t)(cap - modlen), f)) > 0) {
		modlen += n;
		if (modlen == cap) {
			cap *= 2;
			mod = (unsigned char *)realloc(mod, cap);
		}
	}
	if (!mod)
		die("out of memory");
	if (modlen < 600)
		die("too short for a module");
	memcpy(sig, mod + 1080, 4);
	sig[4] = 0;
	nsmp = 31;
	nch = 0;
	if (modlen >= 1084) {
		if (!strcmp(sig, "M.K.") || !strcmp(sig, "M!K!") || !strcmp(sig, "FLT4") ||
		    !strcmp(sig, "4CHN") || !strcmp(sig, "M&K!") || !strcmp(sig, "N.T."))
			nch = 4;
		else if (!strcmp(sig, "FLT8")) {
			nch = 8;	/* Startrekker: two 4-channel patterns a row */
			flt8 = 1;
		} else if (!strcmp(sig, "OKTA") || !strcmp(sig, "CD81") ||
		    !strcmp(sig, "8CHN"))
			nch = 8;
		else if (sig[1] == 'C' && sig[2] == 'H' && sig[3] == 'N' &&
		    sig[0] >= '1' && sig[0] <= '9')
			nch = sig[0] - '0';
		else if (sig[2] == 'C' && sig[3] == 'H' && sig[0] >= '1' && sig[0] <= '3' &&
		    sig[1] >= '0' && sig[1] <= '9')
			nch = (sig[0] - '0') * 10 + sig[1] - '0';
	}
	if (!nch) {			/* Soundtracker: 15 samples, no signature */
		nsmp = 15;
		nch = 4;
	}
	if (nch > MAXCH) {
		fprintf(stderr, "tmod: %d channels; this player mixes at most %d\n", nch, MAXCH);
		exit(1);
	}
	memcpy(title, mod, 20);
	title[20] = 0;
	off = 20;
	for (i = 1; i <= nsmp; i++) {
		unsigned char *h = mod + off;
		Sample *s = &smp[i];
		memcpy(s->name, h, 22);
		s->name[22] = 0;
		s->len = 2L * rd16(h + 22);
		s->ft = h[24] & 15;
		if (s->ft > 7)
			s->ft -= 16;
		s->vol = h[25] > 64 ? 64 : h[25];
		s->lstart = 2L * rd16(h + 26);
		s->llen = 2L * rd16(h + 28);
		off += 30;
	}
	songlen = mod[off];
	restart = mod[off + 1];
	if (songlen < 1 || songlen > 128)
		die("not a module (song length)");
	if (restart >= songlen)
		restart = 0;
	memcpy(order, mod + off + 2, 128);
	off += 130;
	if (nsmp == 31)
		off += 4;
	maxp = 0;
	for (i = 0; i < 128; i++)
		if (order[i] > maxp && (i < songlen || order[i] < 100))
			maxp = order[i];
	npat = maxp + 1;
	if (nch == 4 && !flt8 && nsmp == 31) {
		/* an 8-channel module saved as M.K. (some PC trackers did):
		 * the file is exactly that long, and not the 4-channel length */
		long slen = 0, p4 = off + (long)npat * 1024, p8 = off + (long)npat * 2048;
		for (i = 1; i <= nsmp; i++)
			slen += smp[i].len;
		if (p4 + slen != modlen && p8 + slen == modlen)
			nch = 8;
	}
	pat = mod + off;
	if (flt8)	/* in 4-channel halves: the order list names the first */
		off += (long)((maxp | 1) + 1) * 64 * 4 * 4;
	else
		off += (long)npat * 64 * nch * 4;
	if (off > modlen)
		die("not a module (patterns run past the end)");
	{	/* some trackers save patterns the order list never plays: when
		 * the samples fit exactly at the end of the file after whole
		 * patterns, they are there */
		long slen = 0, at, psize = flt8 ? 64L * 16 : 64L * nch * 4;
		for (i = 1; i <= nsmp; i++)
			slen += smp[i].len;
		at = modlen - slen;
		if (at > off && (at - (long)(pat - mod)) % psize == 0)
			off = at;
	}
	for (i = 1; i <= nsmp; i++) {
		Sample *s = &smp[i];
		if (off + s->len > modlen)		/* a cut-short file: what is there */
			s->len = modlen - off > 0 ? modlen - off : 0;
		s->data = (signed char *)(mod + off);
		off += s->len;
		if (s->lstart + s->llen > s->len) {	/* some trackers saved bytes */
			if (s->lstart / 2 + s->llen <= s->len)
				s->lstart /= 2;
			else
				s->llen = s->len - s->lstart;
		}
		if (s->llen <= 2 || s->lstart >= s->len)
			s->llen = 0;
		if (s->len <= 2)
			s->len = 0;
	}
}

/* the step through a sample for a period: Paula's clock / period / rate,
 * in 16.16, without 64-bit arithmetic */
static long stepfor(int period)
{
	unsigned long f16, q, r;

	if (period < 1)
		return 0;
	f16 = (unsigned long)PAULA * 16 / (unsigned long)period;	/* Hz * 16 */
	q = f16 / (unsigned long)rate;
	r = f16 % (unsigned long)rate;
	return (long)((q << 12) + (r << 12) / (unsigned long)rate);
}

static void trigger(Chan *c)
{
	c->pos = 0;
	c->frac = 0;
	c->on = c->s && c->s->len > 0;
	if (c->offset && c->s) {
		c->pos = c->offset;
		if (c->pos >= c->s->len) {
			if (c->s->llen)
				c->pos = c->s->lstart;
			else
				c->on = 0;
		}
	}
	if (!(c->vibwave & 4))
		c->vibpos = 0;
	if (!(c->trewave & 4))
		c->trepos = 0;
}

static int wave(int kind, int pos)
{
	switch (kind & 3) {
	case 0:
		return pos & 32 ? -(int)sine[pos & 31] : sine[pos & 31];
	case 1:				/* ramp down */
		return pos & 32 ? 255 - ((pos & 31) << 3) : -((pos & 31) << 3);
	default:			/* square */
		return pos & 32 ? -255 : 255;
	}
}

static void volslide(Chan *c, int arg)
{
	if (arg & 0xF0)
		c->vol += arg >> 4;
	else
		c->vol -= arg & 15;
	if (c->vol > 64)
		c->vol = 64;
	if (c->vol < 0)
		c->vol = 0;
}

static void toneporta(Chan *c)
{
	if (!c->portatarget)
		return;
	if (c->period < c->portatarget) {
		c->period += c->portaspd;
		if (c->period > c->portatarget)
			c->period = c->portatarget;
	} else if (c->period > c->portatarget) {
		c->period -= c->portaspd;
		if (c->period < c->portatarget)
			c->period = c->portatarget;
	}
	c->outper = c->period;
}

static void vibrato(Chan *c)
{
	c->outper = c->period + (wave(c->vibwave, c->vibpos) * c->vibdep >> 7);
	c->vibpos = (c->vibpos + c->vibspd) & 63;
}

/* a new row: notes, instruments, and the effects of tick 0 */
static void dorow(void)
{
	unsigned char *base = pat + ((long)order[ord] * 64 + row) * nch * 4;
	int i;

	for (i = 0; i < nch; i++) {
		/* FLT8: channels 0-3 in the even pattern, 4-7 in the odd one */
		unsigned char *r = !flt8 ? base + i * 4 :
		    pat + ((long)((order[ord] & ~1) + (i >> 2)) * 64 + row) * 16 + (i & 3) * 4;
		Chan *c = &ch[i];
		int note = (r[0] & 15) << 8 | r[1];
		int sn = (r[0] & 0xF0) | r[2] >> 4;
		int fx = r[2] & 15, arg = r[3];

		c->note = note;
		c->smp = sn;
		c->fx = fx;
		c->arg = arg;
		c->delaynote = 0;
		if (sn >= 1 && sn <= nsmp) {
			c->s = &smp[sn];
			c->vol = c->s->vol;
			c->ft = c->s->ft;
		}
		if (fx == 0xE && (arg >> 4) == 5)
			c->ft = (arg & 15) > 7 ? (arg & 15) - 16 : arg & 15;
		if (fx != 9)
			c->offset = 0;
		if (note) {
			int p = finetuned(note, c->ft);
			if (fx == 3 || fx == 5) {
				c->portatarget = p;
			} else if (fx == 0xE && (arg >> 4) == 0xD && (arg & 15)) {
				c->delaynote = arg & 15;
			} else {
				c->period = p;
				if (fx == 9) {
					if (arg)
						c->offset = (long)arg << 8;
				}
				trigger(c);
			}
		}
		c->outper = c->period;
		switch (fx) {
		case 3:
			if (arg)
				c->portaspd = arg;
			break;
		case 4:
			if (arg & 15)
				c->vibdep = arg & 15;
			if (arg >> 4)
				c->vibspd = arg >> 4;
			break;
		case 7:
			if (arg & 15)
				c->tredep = arg & 15;
			if (arg >> 4)
				c->trespd = arg >> 4;
			break;
		case 0xB:
			nextord = arg;
			nextrow = 0;
			jump = 1;
			break;
		case 0xC:
			c->vol = arg > 64 ? 64 : arg;
			break;
		case 0xD:
			if (!jump)
				nextord = ord + 1;
			nextrow = (arg >> 4) * 10 + (arg & 15);
			if (nextrow > 63)
				nextrow = 0;
			jump = 1;
			break;
		case 0xE:
			switch (arg >> 4) {
			case 1:
				c->period -= arg & 15;
				if (c->period < 113)
					c->period = 113;
				c->outper = c->period;
				break;
			case 2:
				c->period += arg & 15;
				if (c->period > 856)
					c->period = 856;
				c->outper = c->period;
				break;
			case 4:
				c->vibwave = arg & 7;
				break;
			case 6:
				if (!(arg & 15)) {
					c->looprow = row;
				} else {
					if (!c->loopcnt)
						c->loopcnt = arg & 15;
					else
						c->loopcnt--;
					if (c->loopcnt) {
						nextrow = c->looprow;
						nextord = ord;
						jump = 2;
					}
				}
				break;
			case 7:
				c->trewave = arg & 7;
				break;
			case 0xA:
				volslide(c, (arg & 15) << 4);
				break;
			case 0xB:
				volslide(c, arg & 15);
				break;
			case 0xC:
				if (!(arg & 15))
					c->vol = 0;
				break;
			case 0xE:
				if (!patdelaycnt)
					patdelay = arg & 15;
				break;
			}
			break;
		case 0xF:
			if (arg == 0)
				;			/* PT: no change (some players stop) */
			else if (arg < 32)
				speed = arg;
			else
				bpm = arg;
			break;
		}
		c->outvol = c->vol;
		if (fx == 0 && arg)		/* arpeggio's first note is the row's */
			c->outper = c->period;
	}
}

/* ticks after the first */
static void dotick(void)
{
	int i;

	for (i = 0; i < nch; i++) {
		Chan *c = &ch[i];
		int arg = c->arg, n;

		c->outper = c->period;
		c->outvol = c->vol;
		switch (c->fx) {
		case 0:
			if (arg) {
				int k = tick % 3, ofs = k == 1 ? arg >> 4 : k == 2 ? arg & 15 : 0;
				n = pernote(c->period);
				if (n >= 0 && ofs) {
					n += ofs;
					c->outper = n < 36 ? pertab[c->ft & 15][n] : pertab[c->ft & 15][35];
				}
			}
			break;
		case 1:
			c->period -= arg;
			if (c->period < 113)
				c->period = 113;
			c->outper = c->period;
			break;
		case 2:
			c->period += arg;
			if (c->period > 856)
				c->period = 856;
			c->outper = c->period;
			break;
		case 3:
			toneporta(c);
			break;
		case 4:
			vibrato(c);
			break;
		case 5:
			toneporta(c);
			volslide(c, arg);
			c->outvol = c->vol;
			break;
		case 6:
			vibrato(c);
			volslide(c, arg);
			c->outvol = c->vol;
			break;
		case 7:
			c->outvol = c->vol + (wave(c->trewave, c->trepos) * c->tredep >> 6);
			if (c->outvol < 0)
				c->outvol = 0;
			if (c->outvol > 64)
				c->outvol = 64;
			c->trepos = (c->trepos + c->trespd) & 63;
			break;
		case 0xA:
			volslide(c, arg);
			c->outvol = c->vol;
			break;
		case 0xE:
			switch (arg >> 4) {
			case 9:
				if ((arg & 15) && tick % (arg & 15) == 0)
					trigger(c);
				break;
			case 0xC:
				if (tick == (arg & 15)) {
					c->vol = 0;
					c->outvol = 0;
				}
				break;
			case 0xD:
				if (c->delaynote && tick == c->delaynote && c->note) {
					c->period = finetuned(c->note, c->ft);
					c->outper = c->period;
					trigger(c);
				}
				break;
			}
			break;
		}
	}
}

/* one tick of sound into l/r (ints, n samples) */
static int mixl[MAXTICK], mixr[MAXTICK];
/* a sample byte times a volume, looked up: the 68030's 32-bit multiply
 * costs about 44 cycles, a table read 4-7 */
static short voltab[65][256];

static void mkvoltab(void)
{
	int v, b;

	for (v = 0; v <= 64; v++)
		for (b = 0; b < 256; b++)
			voltab[v][b] = (short)((b < 128 ? b : b - 256) * v);
}

static void mix(int n)
{
	int i, k;

	memset(mixl, 0, n * sizeof(int));
	memset(mixr, 0, n * sizeof(int));
	for (i = 0; i < nch; i++) {
		Chan *c = &ch[i];
		Sample *s = c->s;
		int *out = ((i & 3) == 1 || (i & 3) == 2) ? mixr : mixl;	/* Paula: L R R L */
		long end, step;
		register unsigned char *d;
		register const short *vt;
		register int *o;
		register long pos;
		register unsigned int frac, sf;	/* 32 bits on the TT and on a PC: the carry is the wrap */
		register long si;
		register int run;

		if (!c->on || !s || !s->len)
			continue;
		step = stepfor(c->outper);
		if (!step || !c->outvol)
			continue;
		vt = voltab[c->outvol];
		d = (unsigned char *)s->data;
		pos = c->pos;
		frac = c->frac;
		si = step >> 16;
		sf = (unsigned int)(step & 0xFFFF) << 16;	/* the fraction in the top half: its carry is the step's */
		frac <<= 16;
		end = s->llen ? s->lstart + s->llen : s->len;
		k = 0;
		while (k < n) {
			long safe;

			if (pos >= end) {
				if (!s->llen) {
					c->on = 0;
					break;
				}
				do
					pos -= s->llen;
				while (pos >= end);
			}
			/* samples that cannot reach the end: each step moves at
			 * most si + 1 bytes, so no end test inside the loop */
			safe = (end - pos - 1) / (si + 1) + 1;
			run = n - k < safe ? n - k : (int)safe;
			o = out + k;
			k += run;
#ifdef TMOD_ASV
			{
				/* sp1/tools/snd/mixbench's loop E (about 6% of the TT
				 * a voice at 25 kHz): the fraction as add.w, which
				 * sets X, and addx.l for the whole part; the volume
				 * from the word table, added to the long accumulator.
				 * 0 sample, 4 table, 8 accumulator, 12 count-1,
				 * 16 position, 20 fraction (low word), 24 step
				 * fraction, 28 step whole part */
				long st[8];

				st[0] = (long)d; st[1] = (long)vt; st[2] = (long)o;
				st[3] = run - 1; st[4] = pos; st[5] = (long)(frac >> 16);
				st[6] = (long)(sf >> 16); st[7] = si;
				asm volatile(
				"	mov.l %0,%%a3\n"
				"	mov.l (%%a3),%%a0\n"
				"	mov.l 4(%%a3),%%a1\n"
				"	mov.l 8(%%a3),%%a2\n"
				"	mov.l 12(%%a3),%%d4\n"
				"	mov.l 16(%%a3),%%d0\n"
				"	mov.l 20(%%a3),%%d1\n"
				"	mov.l 24(%%a3),%%d2\n"
				"	mov.l 28(%%a3),%%d3\n"
				"	clr.l %%d5\n"
				"1:	mov.b (%%a0,%%d0.l),%%d5\n"
				"	mov.w (%%a1,%%d5.w*2),%%d6\n"
				"	ext.l %%d6\n"
				"	add.l %%d6,(%%a2)+\n"
				"	add.w %%d2,%%d1\n"
				"	addx.l %%d3,%%d0\n"
				"	dbra %%d4,1b\n"
				"	mov.l %%d0,16(%%a3)\n"
				"	mov.l %%d1,20(%%a3)\n"
				: : "a"(st)
				: "d0", "d1", "d2", "d3", "d4", "d5", "d6", "a0", "a1", "a2", "a3", "cc", "memory");
				pos = st[4];
				frac = (unsigned int)(st[5] & 0xFFFF) << 16;
			}
#else
			while (--run >= 0) {
				unsigned int f2;

				*o++ += vt[d[pos]];
				f2 = frac + sf;
				pos += si + (f2 < frac);		/* the carry out of the fraction */
				frac = f2;
			}
#endif
		}
		c->pos = pos;
		c->frac = (unsigned)(frac >> 16);
	}
}

/* ints to 8-bit samples: two channels a side at most 2 * 127 * 64 */
static signed char obuf[MAXTICK * 2];

/* the blend toward the other side, as a shift: -s 100 none, 75 an
 * eighth, 50 a quarter, 25 or less a half (about mono); no multiply per
 * sample */
static int blend;

static int out8(int n)
{
	register int k, a, b, l, r;
	register int shift = nch > 4 ? 8 : 7, bs = blend;
	register signed char *o = obuf;
	register int *pl = mixl, *pr = mixr;

	for (k = 0; k < n; k++) {
		l = *pl++;
		r = *pr++;
		if (stereo) {
			if (bs) {
				a = l - ((l - r) >> bs);
				b = r - ((r - l) >> bs);
			} else {
				a = l;
				b = r;
			}
			a >>= shift;
			b >>= shift;
			*o++ = a > 127 ? 127 : a < -128 ? -128 : a;
			*o++ = b > 127 ? 127 : b < -128 ? -128 : b;
		} else {
			a = (l + r) >> (shift + 1);
			*o++ = a > 127 ? 127 : a < -128 ? -128 : a;
		}
	}
	return (int)(o - obuf);
}

static FILE *wav;
static long wavbytes;
static int afd = -1;

static void put(int n)
{
	int len = out8(n);

	if (bench) {
		benchsamples += n;
		return;
	}
	if (wav) {
		int k;
		for (k = 0; k < len; k++)
			putc((unsigned char)(obuf[k] + 128), wav);
		wavbytes += len;
		return;
	}
	{
		signed char *p = obuf;
		while (len > 0) {
			int w = (int)write(afd, p, (size_t)len);
			if (w <= 0) {
				if (stop)
					return;
				perror("tmod: /dev/audio");
				exit(1);
			}
			p += w;
			len -= w;
		}
	}
}

static void le32(unsigned char *p, unsigned long v)
{
	p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8);
	p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24);
}

static void wavhead(void)
{
	unsigned char h[44];
	int chans = stereo ? 2 : 1;

	memcpy(h, "RIFF", 4); le32(h + 4, 36 + wavbytes);
	memcpy(h + 8, "WAVEfmt ", 8); le32(h + 16, 16);
	h[20] = 1; h[21] = 0; h[22] = (unsigned char)chans; h[23] = 0;
	le32(h + 24, rate); le32(h + 28, (unsigned long)rate * chans);
	h[32] = (unsigned char)chans; h[33] = 0; h[34] = 8; h[35] = 0;
	memcpy(h + 36, "data", 4); le32(h + 40, wavbytes);
	fseek(wav, 0L, SEEK_SET);
	fwrite(h, 1, 44, wav);
}

static void onint(int sig)
{
	stop = 1;
}

/* the next row; 0 at the song's end */
static int advance(void)
{
	int lp, i;

	if (patdelay) {
		patdelaycnt = patdelay;
		patdelay = 0;
	}
	if (patdelaycnt) {
		patdelaycnt--;
		if (patdelaycnt)
			return 1;		/* the row again, its notes not */
	}
	if (jump) {
		ord = nextord;
		row = nextrow;
		jump = 0;
	} else if (++row >= 64) {
		row = 0;
		ord++;
	}
	if (ord >= songlen) {
		if (!loop)
			return 0;
		ord = restart;
	}
	/* where it has been before (not inside a pattern loop): the song loops */
	lp = 0;
	for (i = 0; i < nch; i++)
		if (ch[i].loopcnt)
			lp = 1;
	if (!lp && (visited[ord][row >> 3] & (1 << (row & 7)))) {
		if (!loop)
			return 0;
		memset(visited, 0, sizeof visited);
	}
	visited[ord][row >> 3] |= (unsigned char)(1 << (row & 7));
	return 2;
}

static void usage(void)
{
	fprintf(stderr, "usage: tmod [-r rate] [-m] [-s sep] [-l] [-q] [-b] [-o out.wav] [file.mod | -]\n");
	exit(2);
}

int main(int argc, char **argv)
{
	FILE *f;
	char *file = 0, *wavname = 0;
	int i, a, lastrow = -1, lastord = -1;

	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-r") && i + 1 < argc)
			rate = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-m"))
			stereo = 0;
		else if (!strcmp(argv[i], "-s") && i + 1 < argc)
			sep = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-l"))
			loop = 1;
		else if (!strcmp(argv[i], "-q"))
			quiet = 1;
		else if (!strcmp(argv[i], "-b"))
			bench = quiet = 1;
		else if (!strcmp(argv[i], "-o") && i + 1 < argc)
			wavname = argv[++i];
		else if (argv[i][0] == '-' && argv[i][1])
			usage();
		else if (!file)
			file = argv[i];
		else
			usage();
	}
	if (!file)
		usage();
	if (sep < 0)
		sep = 0;
	if (sep > 100)
		sep = 100;
	/* the TT's four rates */
	if (rate < 9000)
		rate = 6258;
	else if (rate < 18000)
		rate = 12517;
	else if (rate < 37000)
		rate = 25033;
	else
		rate = 50066;
	f = strcmp(file, "-") ? fopen(file, "rb") : stdin;
	if (!f) {
		perror(file);
		return 1;
	}
	load(f);
	if (f != stdin)
		fclose(f);
	mkpertab();
	mkvoltab();
	blend = sep >= 88 ? 0 : sep >= 63 ? 3 : sep >= 38 ? 2 : 1;
	if (bench) {
		;
	} else if (wavname) {
		wav = fopen(wavname, "wb");
		if (!wav) {
			perror(wavname);
			return 1;
		}
		fseek(wav, 44L, SEEK_SET);
	} else {
#ifdef TMOD_ASV
		afd = open("/dev/audio", O_WRONLY);
		if (afd < 0) {
			perror("tmod: /dev/audio");
			return 1;
		}
		a = rate;
		rate = ioctl(afd, SND_SETRATE, a);
		if (rate <= 0)
			rate = a;
		ioctl(afd, SND_SETSTEREO, stereo);
		if (!realtime() && !quiet)
			fprintf(stderr, "tmod: not in the real-time class (root only): "
				"other busy programs may make the sound chop\n");
#else
		die("this build writes WAV files only (-o)");
#endif
	}
	signal(SIGINT, onint);
	signal(SIGTERM, onint);
	if (!quiet)
		printf("%s  (%d channels, %d samples, %d positions, %d Hz %s)\n",
		       title[0] ? title : "(no title)", nch, nsmp, songlen, rate,
		       stereo ? "stereo" : "mono");
	for (i = 0; i < MAXCH; i++)
		memset(&ch[i], 0, sizeof ch[i]);
	ord = 0;
	row = 0;
	visited[0][0] = 1;
	a = 2;
	while (!stop) {
		long spt;

		if (a == 2)
			dorow();
		tick = 0;
		while (tick < speed && !stop) {
			if (tick)
				dotick();
			/* samples a tick: rate * 2.5 / bpm, the fraction carried */
			tickfrac += (long)rate * 5;
			spt = tickfrac / (bpm * 2);
			tickfrac -= spt * bpm * 2;
			while (spt > 0) {
				int n = spt > MAXTICK ? MAXTICK : (int)spt;
				mix(n);
				put(n);
				spt -= n;
			}
			tick++;
		}
		if (!quiet && !wav && (row != lastrow || ord != lastord)) {
			printf("\r  position %3d/%-3d  pattern %3d  row %2d ", ord, songlen,
			       order[ord], row);
			fflush(stdout);
			lastrow = row;
			lastord = ord;
		}
		if (getenv("TMOD_TRACE") && (row == 0 || jump))
			fprintf(stderr, "ord %d pat %d row %d speed %d bpm %d jump %d->%d.%d\n",
				ord, order[ord], row, speed, bpm, jump, nextord, nextrow);
		a = advance();
		if (!a)
			break;
	}
	if (!quiet && !wav)
		printf("\n");
	if (bench) {
		struct tms t;
		long hz = sysconf(_SC_CLK_TCK);
		long cpu, song = benchsamples * 100 / rate;	/* 1/100 s */
		times(&t);
		cpu = (long)(t.tms_utime + t.tms_stime) * 100 / hz;
		printf("%d channels at %d Hz %s: %ld.%02ld s of song mixed in %ld.%02ld s of CPU (%ld%%)\n",
		       nch, rate, stereo ? "stereo" : "mono", song / 100, song % 100,
		       cpu / 100, cpu % 100, song ? cpu * 100 / song : 0);
	}
	if (wav) {
		wavhead();
		fclose(wav);
	}
#ifdef TMOD_ASV
	if (afd >= 0) {
		/* the queue ran dry: the TT could not mix this fast (a lower
		 * rate, -m or fewer other programs). Read before the drain,
		 * which the driver counts as one too */
		int u = ioctl(afd, SND_GETUNDERRUNS, 0);
		if (!stop)
			ioctl(afd, SND_DRAIN, 0);
		if (u > 0)
			fprintf(stderr, "tmod: the sound ran dry %d time%s: try -r 12517 or -m\n",
				u, u == 1 ? "" : "s");
	}
#endif
	return 0;
}
