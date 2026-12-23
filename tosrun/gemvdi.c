/* gemvdi.c - tosgem's VDI. Included by gem.c. */

struct vws {				/* a virtual workstation */
	int	used, mode;
	int	ltype, lwidth, lcolor, lbeg, lend;
	unsigned short ludsty;
	int	finter, fstyle, fcolor, fperim;
	int	tcolor, thalign, tvalign, teff;
	const struct font *font;
	int	mtype, mheight, mcolor;
	int	clip, cx, cy, cw, ch;
	int	face, pt;		/* GDOS: a face from 1 up, and its size */
	XFontStruct *xf;		/* the X font for them, if open */
};
#define NVWS	16
static struct vws vws[NVWS + 1];

static void work_out(short *o, short *p)	/* v_opnvwk's answer */
{
	static const short dev[45] = {
		0, 0, 0, 278, 278, 3, 7, 0, 6, 8, 3, 24, 12, 16, 10,
		1, 2, 3, 4, 5, 6, 7, 8, 9, 10,			/* GDPs */
		3, 0, 3, 3, 3, 0, 3, 0, 3, 2,			/* their attributes */
		1, 1, 1, 0, 256, 2, 1, 1, 1, 2 };
	static const short pts[12] = { 5, 4, 7, 13, 1, 0, 40, 0, 15, 11, 120, 88 };

	memcpy(o, dev, sizeof dev);
	o[0] = sw - 1; o[1] = sh - 1;
	o[39] = 0;				/* any number of colours to mix */
	memcpy(p, pts, sizeof pts);
}

/* where a call that touches x,y,w,h draws */
static int aim(struct vws *v, int x, int y, int w, int h)
{
	struct surf *s;

	if (v->clip) {
		s = pick(v->cx, v->cy, v->cw, v->ch);
		target(s, v->cx, v->cy, v->cw, v->ch);
	} else {
		s = pick(x, y, w, h);
		target(s, -32000, -32000, 64000, 64000);
	}
	return D.s != 0;
}

static void vfill(struct vws *v, int x0, int y0, int x1, int y1, int perim)
{
	int t, x, y, w, h;

	if (x0 > x1) t = x0, x0 = x1, x1 = t;
	if (y0 > y1) t = y0, y0 = y1, y1 = t;
	x = x0; y = y0; w = x1 - x0 + 1; h = y1 - y0 + 1;
	if (!aim(v, x, y, w, h))
		return;
	fill(x, y, w, h, v->finter, v->fstyle, v->fcolor, v->mode);
	if (perim && v->fperim) {
		if (v->mode == XOR)
			invert(x, y, w, 1), invert(x, y1, w, 1), invert(x, y + 1, 1, h - 2), invert(x1, y + 1, 1, h - 2);
		else
			frame(x, y, w, h, 1, v->fcolor);
	}
}

/* the GC as the line attributes say */
static void line_gc(struct vws *v)
{
	static const unsigned short mask[] = { 0xffff, 0xffff, 0xfff0, 0xe0e0, 0xff18, 0xff00, 0xf191 };
	unsigned m = v->ltype == 7 ? v->ludsty : mask[v->ltype >= 1 && v->ltype <= 6 ? v->ltype : 1];
	char d[16];
	int n = 0, i, run = 0, on = 1, st = LineSolid;

	if (m != 0xffff && m != 0) {
		while (!(m & 0x8000) || (m & 1))	/* begin with a stroke */
			m = (m << 1 | m >> 15) & 0xffff;
		for (i = 0; i < 16; i++) {
			int b = m >> (15 - i) & 1;

			if (b != on)
				d[n++] = run, run = 0, on = b;
			run++;
		}
		d[n++] = run;
		if (n & 1)
			d[0] += d[--n];
		XSetDashes(dpy, gc, 0, d, n);
		st = v->mode == REPLACE ? LineDoubleDash : LineOnOffDash;
	}
	ink(v->mode, v->lcolor);
	XSetLineAttributes(dpy, gc, v->lwidth <= 1 ? 0 : v->lwidth, st, CapButt, JoinMiter);
}

static void vline(struct vws *v, short *p, int n)
{
	XPoint xp[256];
	int i, x0, y0, x1, y1, e = v->lwidth / 2 + 1;

	if (n < 1)
		return;
	x0 = x1 = p[0]; y0 = y1 = p[1];
	for (i = 1; i < n; i++) {
		if (p[2 * i] < x0) x0 = p[2 * i];
		if (p[2 * i] > x1) x1 = p[2 * i];
		if (p[2 * i + 1] < y0) y0 = p[2 * i + 1];
		if (p[2 * i + 1] > y1) y1 = p[2 * i + 1];
	}
	if (!aim(v, x0, y0, x1 - x0 + 1, y1 - y0 + 1) || !damage(x0 - e, y0 - e, x1 + e + 1, y1 + e + 1))
		return;
	if (n == 2 && (x0 == x1 || y0 == y1) && v->ltype == 1 && v->lwidth <= 1) {
		if (v->mode == XOR)
			invert(x0, y0, x1 - x0 + 1, y1 - y0 + 1);
		else
			box(x0, y0, x1 - x0 + 1, y1 - y0 + 1, v->lcolor);
		return;
	}
	line_gc(v);
	while (n > 1) {
		int k = n > 256 ? 256 : n;

		for (i = 0; i < k; i++)
			xp[i].x = p[2 * i] - D.s->x, xp[i].y = p[2 * i + 1] - D.s->y;
		XDrawLines(dpy, D.s->pix, gc, xp, k, CoordModeOrigin);
		p += 2 * (k - 1);
		n -= k - 1;
	}
	XSetLineAttributes(dpy, gc, 0, LineSolid, CapButt, JoinMiter);
}

static void vtext(struct vws *v, int x, int y, short *s, int n)
{
	const struct font *f = v->font;
	char b[256];
	int i, w;

	if (n > 255)
		n = 255;
	for (i = 0; i < n; i++)
		b[i] = s[i];
	w = n * f->w;
	x -= v->thalign == 1 ? w / 2 : v->thalign == 2 ? w : 0;
	switch (v->tvalign) {		/* what y is */
	case 0: y -= f->top; break;
	case 1: y -= f->top - f->half; break;
	case 2: y -= f->top - f->ascent; break;
	case 3: case 4: y -= f->h - 1; break;
	}
	if (aim(v, x, y, w, f->h))
		text_in(f, x, y, b, n, v->mode, v->tcolor, 0, v->teff);
}

/* a filled polygon by the VDI's own rule, after EmuTOS's clc_flit: the left
 * and right edges belong to it, the top line does not. X's rule differs, and
 * programs invert an area and invert it back with polygons of other shapes.
 * Lines alike go out as one box */
#define MAXCUT	64

static void vpoly(struct vws *v, short *p, int n)
{
	int x0 = 32000, y0 = 32000, x1 = -32000, y1 = -32000, i, k, y, nc, on = 0, oy = 0;
	short cut[MAXCUT], old[MAXCUT], c;

	if (n < 3)
		return;
	for (i = 0; i < n; i++) {
		if (p[2 * i] < x0) x0 = p[2 * i];
		if (p[2 * i] > x1) x1 = p[2 * i];
		if (p[2 * i + 1] < y0) y0 = p[2 * i + 1];
		if (p[2 * i + 1] > y1) y1 = p[2 * i + 1];
	}
	if (!aim(v, x0, y0, x1 - x0 + 1, y1 - y0 + 1))
		return;
	if (y1 >= D.y1) y1 = D.y1 - 1;
	if (y0 < D.y0 - 1) y0 = D.y0 - 1;
	for (y = y1; y >= y0; y--) {
		nc = 0;
		for (i = 0; y > y0 && i < n && nc < MAXCUT; i++) {
			short *a = p + 2 * i, *b = i + 1 < n ? a + 2 : p;
			int dy = b[1] - a[1], d1 = y - a[1], d2 = y - b[1], dx = (b[0] - a[0]) * 2;

			if (dy == 0 || (d1 ^ d2) >= 0)
				continue;
			c = dx < 0 ? (((long)d2 * dx / dy + 1) >> 1) + b[0] : (((long)d1 * dx / dy + 1) >> 1) + a[0];
			for (k = nc++; k > 0 && cut[k - 1] > c; k--)
				cut[k] = cut[k - 1];
			cut[k] = c;
		}
		nc &= ~1;
		if (nc == on && memcmp(cut, old, nc * sizeof *cut) == 0)
			continue;
		for (i = 0; i < on; i += 2)		/* lines y+1 to oy */
			fill(old[i], y + 1, old[i + 1] - old[i] + 1, oy - y, v->finter, v->fstyle, v->fcolor, v->mode);
		memcpy(old, cut, nc * sizeof *cut);
		on = nc;
		oy = y;
	}
	if (v->fperim) {
		struct vws w;

		w = *v;
		w.lcolor = v->fcolor; w.ltype = 1; w.lwidth = 1;
		vline(&w, p, n);
		if (p[0] != p[2 * n - 2] || p[1] != p[2 * n - 1]) {
			short q[4];

			memcpy(q, p + 2 * n - 2, 4);
			memcpy(q + 2, p, 4);
			vline(&w, q, 2);
		}
	}
}

#include "gemfont.c"

/* arcs, circles, ellipses, rounded boxes; angles in tenths of a degree */
static void vgdp(struct vws *v, int n, short *in, short *p)
{
	int x, y, rx, ry, a0 = 0, a1 = 360 * 64, filled = 1, w, h;

	switch (n) {
	case 1:					/* v_bar */
		vfill(v, p[0], p[1], p[2], p[3], 1);
		return;
	case 8: case 9: {			/* v_rbox, v_rfbox */
		int x0 = p[0] < p[2] ? p[0] : p[2], y0 = p[1] < p[3] ? p[1] : p[3];

		w = abs(p[2] - p[0]) + 1; h = abs(p[3] - p[1]) + 1;
		if (n == 9) {
			vfill(v, x0, y0, x0 + w - 1, y0 + h - 1, 1);
			return;
		}
		if (aim(v, x0, y0, w, h))
			frame(x0, y0, w, h, v->lwidth > 1 ? v->lwidth : 1, v->lcolor);
		return;
	}
	case 10:				/* v_justified: see vdi() */
		return;
	case 2: case 3:				/* v_arc, v_pieslice */
		x = p[0]; y = p[1]; rx = ry = p[6];
		a0 = in[0] * 64 / 10; a1 = (in[1] - in[0]) * 64 / 10;
		filled = n == 3;
		break;
	case 4:					/* v_circle */
		x = p[0]; y = p[1]; rx = ry = p[4];
		break;
	case 5:					/* v_ellipse */
		x = p[0]; y = p[1]; rx = p[2]; ry = p[3];
		break;
	case 6: case 7:				/* v_ellarc, v_ellpie */
		x = p[0]; y = p[1]; rx = p[2]; ry = p[3];
		a0 = in[0] * 64 / 10; a1 = (in[1] - in[0]) * 64 / 10;
		filled = n == 7;
		break;
	default:
		if (verbose)
			say("VDI GDP %d not supported", n);
		return;
	}
	if (a1 <= 0)
		a1 += 360 * 64;
	if (!aim(v, x - rx, y - ry, 2 * rx + 1, 2 * ry + 1) || !damage(x - rx - 1, y - ry - 1, x + rx + 2, y + ry + 2))
		return;
	if (filled) {
		ink(v->mode, v->finter ? v->fcolor : 0);
		XFillArc(dpy, D.s->pix, gc, x - rx - D.s->x, y - ry - D.s->y, 2 * rx, 2 * ry, a0, a1);
		if (!v->fperim)
			return;
		ink(v->mode, v->fcolor);
	} else
		line_gc(v);
	XDrawArc(dpy, D.s->pix, gc, x - rx - D.s->x, y - ry - D.s->y, 2 * rx, 2 * ry, a0, a1);
	XSetLineAttributes(dpy, gc, 0, LineSolid, CapButt, JoinMiter);
}

/* ---- rasters --------------------------------------------------------------------- */

/* an MFDB: address (0 the screen), width, height, words a line, form, planes */
#define M_WDW(m)	W((m) + 8)
#define M_PLANES(m)	W((m) + 12)
#define PLANES		4

/* what we keep of the screen in the program's memory is four planes, word by
 * word as on the TT; colours are the first 16 */
static void screen_to_mem(struct surf *s, int x, int y, int w, int h, unsigned char *m, int dx, int dy)
{
	XImage *im;
	int i, j, p, k, st = M_WDW(m) * 2 * M_PLANES(m), np = M_PLANES(m);
	unsigned char *a = (unsigned char *)L(m);
	unsigned long last = ~0UL;
	int c = 0, x0 = x < s->x ? s->x : x, y0 = y < s->y ? s->y : y;
	int x1 = x + w > s->x + s->w ? s->x + s->w : x + w, y1 = y + h > s->y + s->h ? s->y + s->h : y + h;

	if (x1 <= x0 || y1 <= y0)
		return;
	im = XGetImage(dpy, s->pix, x0 - s->x, y0 - s->y, x1 - x0, y1 - y0, AllPlanes, ZPixmap);
	if (!im)
		return;
	dx += x0 - x; dy += y0 - y;
	for (j = 0; j < y1 - y0; j++)
		for (i = 0; i < x1 - x0; i++) {
			unsigned long v = XGetPixel(im, i, j);
			unsigned short *q = (unsigned short *)(a + (long)(dy + j) * st + ((dx + i) >> 4) * 2 * np);
			unsigned bit = 0x8000 >> ((dx + i) & 15);

			if (v != last) {
				last = v;
				for (k = 0; k < 15 && pen[k] != v; k++)
					;
				c = k;
			}
			for (p = 0; p < np; p++)
				if (c >> p & 1)
					q[p] |= bit;
				else
					q[p] &= ~bit;
		}
	XDestroyImage(im);
}

static void mem_to_screen(unsigned char *m, int sx, int sy, int w, int h, int x, int y, int mode)
{
	int np = M_PLANES(m), st = M_WDW(m) * 2 * np, i, j, p, depth = DefaultDepth(dpy, scr);
	unsigned char *a = (unsigned char *)L(m);
	XImage *im;

	if (!damage(x, y, x + w, y + h))
		return;
	im = XCreateImage(dpy, DefaultVisual(dpy, scr), depth, ZPixmap, 0, (char *)0, w, h, 32, 0);
	if (!im || !(im->data = malloc(im->bytes_per_line * h)))
		return;
	for (j = 0; j < h; j++)
		for (i = 0; i < w; i++) {
			unsigned short *q = (unsigned short *)(a + (long)(sy + j) * st + ((sx + i) >> 4) * 2 * np);
			unsigned bit = 0x8000 >> ((sx + i) & 15);
			int c = 0;

			for (p = 0; p < np; p++)
				if (q[p] & bit)
					c |= 1 << p;
			XPutPixel(im, i, j, np == 1 ? pen[c] : pen[c & 15]);
		}
	XSetFunction(dpy, gc, mode == 6 ? GXxor : GXcopy);
	XPutImage(dpy, D.s->pix, gc, im, 0, 0, x - D.s->x, y - D.s->y, w, h);
	XDestroyImage(im);
}

static void vro_cpyfm(struct vws *v, int mode, short *p, unsigned char *src, unsigned char *dst)
{
	int w = p[2] - p[0] + 1, h = p[3] - p[1] + 1, x = p[4], y = p[5];
	struct surf *s;

	if (w <= 0 || h <= 0)
		return;
	if (L(dst) == 0) {
		if (!aim(v, x, y, w, h))
			return;
		if (mode == 0 || mode == 15) {
			ink(REPLACE, mode == 0 ? 0 : 1);
			if (damage(x, y, x + w, y + h))
				XFillRectangle(dpy, D.s->pix, gc, x - D.s->x, y - D.s->y, w, h);
		} else if (mode == 10)
			invert(x, y, w, h);
		else if (L(src) == 0) {
			if ((s = pick(p[0], p[1], w, h)) != 0 && damage(x, y, x + w, y + h)) {
				XSetFunction(dpy, gc, GXcopy);
				XCopyArea(dpy, s->pix, D.s->pix, gc, p[0] - s->x, p[1] - s->y, w, h,
				    x - D.s->x, y - D.s->y);
			}
		} else
			mem_to_screen(src, p[0], p[1], w, h, x, y, mode);
	} else if (L(src) == 0) {
		if ((s = pick(p[0], p[1], w, h)) != 0 && mode == 3)
			screen_to_mem(s, p[0], p[1], w, h, dst, x, y);
	} else {				/* memory to memory: point by point */
		int np = M_PLANES(src), i, j, k, ss = M_WDW(src) * np, ds = M_WDW(dst) * np;
		unsigned short *a = (unsigned short *)L(src), *b = (unsigned short *)L(dst);

		for (j = 0; j < h; j++)
			for (i = 0; i < w; i++)
				for (k = 0; k < np; k++) {
					unsigned short *q = b + (long)(y + j) * ds + ((x + i) >> 4) * np + k;
					unsigned bit = 0x8000 >> ((x + i) & 15);
					int sb = a[(long)(p[1] + j) * ss + ((p[0] + i) >> 4) * np + k] >>
					    (15 - ((p[0] + i) & 15)) & 1, db = (*q & bit) != 0;

					/* the mode is its truth table */
					if (mode >> (3 - (sb * 2 + db)) & 1)
						*q |= bit;
					else
						*q &= ~bit;
				}
	}
}

static void vr_trnfm(unsigned char *src, unsigned char *dst)
{
	long n = (long)M_WDW(src) * W(src + 6), i;
	int np = M_PLANES(src), k;
	unsigned short *a = (unsigned short *)L(src), *b = (unsigned short *)L(dst), *t;

	if (np > 1) {				/* plane by plane <-> word by word */
		t = (unsigned short *)malloc(n * np * 2);
		for (k = 0; k < np; k++)
			for (i = 0; i < n; i++)
				if (W(src + 10))
					t[i * np + k] = a[k * n + i];
				else
					t[k * n + i] = a[i * np + k];
		memcpy(b, t, n * np * 2);
		free(t);
	} else if (a != b)
		memcpy(b, a, n * 2);
	W(dst + 10) = !W(src + 10);
}

/* ---- the calls ---------------------------------------------------------------------- */

static int pen_ok(int c)
{
	return c < 0 ? 1 : c > 15 ? 1 : c;
}

static void vdi(unsigned char *pb)
{
	short *c = (short *)L(pb), *in = (short *)L(pb + 4), *p = (short *)L(pb + 8), *o = (short *)L(pb + 12),
	    *po = (short *)L(pb + 16);
	int op = c[0], n = c[1], h = c[6], i;
	struct vws *v = &vws[h >= 1 && h <= NVWS ? h : 0];
	const struct font *f;

	if (verbose > 1) {
		char b[300], *q = b;

		for (i = 0; i < c[3] && i < 12; i++)
			q += sprintf(q, " %d", in[i]);
		q += sprintf(q, " |");
		for (i = 0; i < 2 * n && i < 12; i++)
			q += sprintf(q, " %d", p[i]);
		say("VDI %d.%d:%s", op, c[5], b);
	}
	x_open();
	c[2] = c[4] = 0;
	if (!v->font)
		v->font = SYSFONT, v->mode = REPLACE, v->ltype = 1;
	f = v->font;
#define RET(x)	(o[0] = (x), c[4] = 1)
	if (gdos && font_call(v, c, in, p, o, po))
		return;
	switch (op) {
	case 1: case 100:		/* v_opnwk, v_opnvwk */
		for (h = 2; h <= NVWS && vws[h].used; h++)
			;
		if (h > NVWS || op == 1) {
			c[6] = 0;
			return;
		}
		v = &vws[h];
		memset(v, 0, sizeof *v);
		v->used = 1; v->mode = REPLACE; v->font = SYSFONT;
		v->ltype = in[1]; v->lcolor = pen_ok(in[2]); v->lwidth = 1; v->ludsty = 0xffff;
		v->mtype = in[3]; v->mcolor = pen_ok(in[4]); v->mheight = 11;
		v->tcolor = pen_ok(in[6]);
		v->finter = in[7]; v->fstyle = in[8]; v->fcolor = pen_ok(in[9]); v->fperim = 1;
		c[6] = h;
		work_out(o, po);
		c[2] = 6; c[4] = 45;
		return;
	case 2: case 101:		/* v_clswk, v_clsvwk */
		v->used = 0;
		return;
	case 3:				/* v_clrwk */
		return;
	case 4:				/* v_updwk */
		surf_flush();
		return;
	case 5:				/* escapes: cursors and the like */
		if (c[5] == 1)
			o[0] = sh / GH, o[1] = sw / GW, c[4] = 2;
		return;
	case 6:				/* v_pline */
		vline(v, p, n);
		return;
	case 7:				/* v_pmarker: dots and crosses */
		for (i = 0; i < n; i++) {
			int x = p[2 * i], y = p[2 * i + 1], r = v->mtype == 1 ? 0 : v->mheight / 2;

			if (aim(v, x - r, y - r, 2 * r + 1, 2 * r + 1))
				box(x - r, y, 2 * r + 1, 1, v->mcolor), box(x, y - r, 1, 2 * r + 1, v->mcolor);
		}
		return;
	case 8:				/* v_gtext */
		vtext(v, p[0], p[1], in, c[3]);
		return;
	case 9:				/* v_fillarea */
		vpoly(v, p, n);
		return;
	case 11:
		if (c[5] == 10) {	/* v_justified: as it is */
			vtext(v, p[0], p[1], in + 2, c[3] - 2);
			return;
		}
		vgdp(v, c[5], in, p);
		return;
	case 12: case 107:		/* vst_height (pixels), vst_point */
		i = op == 12 ? (p[1] >= 13 ? 10 : p[1] >= 6 ? 9 : 8) : in[0];
		v->font = &fonts[i >= 10 ? 2 : i == 9 ? 1 : 0];
		f = v->font;
		if (op == 107)
			RET(f->point);
		po[0] = f->w - 1; po[1] = f->top; po[2] = f->w; po[3] = f->h;
		c[2] = 2;
		return;
	case 13:			/* vst_rotation: none */
		RET(0);
		return;
	case 14:			/* vs_color: the palette is shared, leave it */
		return;
	case 15: v->ltype = in[0] >= 1 && in[0] <= 7 ? in[0] : 1; RET(v->ltype); return;
	case 16: v->lwidth = p[0] < 1 ? 1 : p[0]; po[0] = v->lwidth; po[1] = 0; c[2] = 1; return;
	case 17: v->lcolor = pen_ok(in[0]); RET(v->lcolor); return;
	case 18: v->mtype = in[0]; RET(in[0]); return;
	case 19: v->mheight = p[1]; po[0] = 15; po[1] = p[1]; c[2] = 1; return;
	case 20: v->mcolor = pen_ok(in[0]); RET(v->mcolor); return;
	case 21: RET(1); return;	/* vst_font: the system font is all there is */
	case 22: v->tcolor = pen_ok(in[0]); RET(v->tcolor); return;
	case 23: v->finter = in[0] >= 0 && in[0] <= 4 ? in[0] : 0; RET(v->finter); return;
	case 24: v->fstyle = in[0]; RET(in[0]); return;
	case 25: v->fcolor = pen_ok(in[0]); RET(v->fcolor); return;
	case 26: {			/* vq_color */
		XColor x;

		o[0] = in[0];
		x.pixel = pen[in[0] & 15];
		XQueryColor(dpy, DefaultColormap(dpy, scr), &x);
		o[1] = x.red * 1000L / 65535; o[2] = x.green * 1000L / 65535; o[3] = x.blue * 1000L / 65535;
		c[4] = 4;
		return;
	}
	case 28: case 31: case 33:	/* locator, string, input modes */
		return;
	case 32: v->mode = in[0] >= 1 && in[0] <= 4 ? in[0] : 1; RET(v->mode); return;
	case 35:			/* vql_attributes */
		o[0] = v->ltype; o[1] = v->lcolor; o[2] = v->mode; po[0] = v->lwidth; c[4] = 3; c[2] = 1;
		return;
	case 37:			/* vqf_attributes */
		o[0] = v->finter; o[1] = v->fcolor; o[2] = v->fstyle; o[3] = v->mode; o[4] = v->fperim; c[4] = 5;
		return;
	case 38:			/* vqt_attributes */
		o[0] = 1; o[1] = v->tcolor; o[2] = 0; o[3] = v->thalign; o[4] = v->tvalign; o[5] = v->mode;
		po[0] = f->w - 1; po[1] = f->top; po[2] = f->w; po[3] = f->h;
		c[4] = 6; c[2] = 2;
		return;
	case 39:			/* vst_alignment */
		v->thalign = in[0] >= 0 && in[0] <= 2 ? in[0] : 0;
		v->tvalign = in[1] >= 0 && in[1] <= 5 ? in[1] : 0;
		o[0] = v->thalign; o[1] = v->tvalign; c[4] = 2;
		return;
	case 102:			/* vq_extnd */
		if (in[0] == 0)
			work_out(o, po);
		else {
			memset(o, 0, 45 * 2);
			memset(po, 0, 12 * 2);
			o[0] = 4;		/* text and drawing on one screen */
			o[1] = 1;
			o[2] = 0x1f;		/* effects */
			o[4] = 4;		/* planes */
			o[5] = 1;		/* a colour table */
			o[6] = 1000;
			o[7] = 1;		/* contour fill */
			o[9] = 4;		/* writing modes */
			o[10] = 2; o[11] = 1; o[12] = 1; o[13] = 1;
			o[14] = 256; o[15] = -1;
			o[16] = 2; o[18] = 1;
		}
		c[2] = 6; c[4] = 45;
		return;
	case 104: v->fperim = in[0] != 0; RET(v->fperim); return;
	case 106: v->teff = in[0] & 15; RET(v->teff); return;
	case 108: v->lbeg = in[0]; v->lend = in[1]; return;
	case 109:			/* vro_cpyfm */
		vro_cpyfm(v, in[0], p, (unsigned char *)L(c + 7), (unsigned char *)L(c + 9));
		return;
	case 110:			/* vr_trnfm */
		vr_trnfm((unsigned char *)L(c + 7), (unsigned char *)L(c + 9));
		return;
	case 111:			/* vsc_form: the program's own mouse shape */
		return;
	case 112:			/* vsf_udpat */
		if (c[3] >= 16)
			memcpy(user_pat, in, 32);
		return;
	case 113: v->ludsty = in[0]; return;
	case 114:			/* vr_recfl */
		vfill(v, p[0], p[1], p[2], p[3], 0);
		return;
	case 115: {			/* vqin_mode */
		RET(1);
		return;
	}
	case 116:			/* vqt_extent: the corners, round from the lower left */
		po[0] = 0; po[1] = 0;
		po[2] = c[3] * f->w; po[3] = 0;
		po[4] = c[3] * f->w; po[5] = f->h;
		po[6] = 0; po[7] = f->h;
		c[2] = 4;
		return;
	case 117:			/* vqt_width */
		o[0] = in[0];
		po[0] = f->w; po[1] = po[2] = po[3] = po[4] = po[5] = 0;
		c[2] = 3; c[4] = 1;
		return;
	case 118: case 119: case 120:	/* timer vector; fonts to load: none */
		RET(0);
		return;
	case 121: {			/* vrt_cpyfm: one plane, in two colours */
		unsigned char *s = (unsigned char *)L(c + 7), *d = (unsigned char *)L(c + 9);
		int w = p[2] - p[0] + 1, hh = p[3] - p[1] + 1;

		if (L(d) != 0 || L(s) == 0) {
			if (verbose)
				say("vrt_cpyfm to memory not supported");
			return;
		}
		if (aim(v, p[4], p[5], w, hh))
			bits(p[4], p[5], w, hh, (unsigned char *)L(s), M_WDW(s) * 2, p[0], p[1], in[0],
			    pen_ok(in[1]), pen_ok(in[2]));
		return;
	}
	case 122: case 123:		/* v_show_c, v_hide_c: X sees to it */
		return;
	case 124:			/* vq_mouse */
		o[0] = btn; po[0] = mx; po[1] = my; c[4] = 1; c[2] = 1;
		return;
	case 125: case 126: case 127:	/* button, motion, cursor vectors */
		L(c + 9) = 0;
		return;
	case 128: RET(kst); return;	/* vq_key_s */
	case 129: {			/* vs_clip */
		int t, x0 = p[0], y0 = p[1], x1 = p[2], y1 = p[3];

		v->clip = in[0];
		if (!in[0])
			return;
		if (x0 > x1) t = x0, x0 = x1, x1 = t;
		if (y0 > y1) t = y0, y0 = y1, y1 = t;
		v->cx = x0; v->cy = y0; v->cw = x1 - x0 + 1; v->ch = y1 - y0 + 1;
		return;
	}
	case 130: {			/* vqt_name */
		static const char name[] = "8x16 system font";

		memset(o, 0, 33 * 2);
		o[0] = 1;
		for (i = 0; name[i]; i++)
			o[1 + i] = name[i];
		c[4] = 33;
		return;
	}
	case 131:			/* vqt_fontinfo */
		o[0] = 0; o[1] = 255;
		memset(po, 0, 20);
		po[0] = f->w; po[1] = f->bottom; po[3] = f->bottom; po[5] = f->half;
		po[7] = f->ascent; po[9] = f->top;
		c[4] = 2; c[2] = 5;
		return;
	}
	if (verbose)
		say("VDI %d.%d not supported", op, c[5]);
}
