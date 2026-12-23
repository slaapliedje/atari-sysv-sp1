/*
 * gem.c - the AES and the VDI (trap #2) for tosrun, on X: every GEM window
 * is an X window of its own. Design: ../doc/gem-layer.md. Included by
 * tosrun.c when it is built as tosgem (-DGEM).
 *
 * GEM coordinates are the program's own affair: a window or dialog has a
 * place on the GEM screen (surf x,y), and drawing and the mouse are offset
 * by it. Where the user has moved the X window to makes no difference, and
 * the program is not told.
 */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <sys/time.h>
#include <sys/select.h>
#include "gemdata.h"

#define GW	8			/* the system font's cell */
#define GH	16

static Display *dpy;
static int scr, sw, sh;			/* the GEM screen is the X screen */
static GC gc;
static Atom wm_delete, wm_protocols;
static unsigned long pen[16];		/* the VDI's first 16 colours */
static short *rsc_global;		/* the program's global array */
static unsigned char *rsc;		/* its resource file, relocated */
static char prog_path[1100];		/* C:\DIR\PROG.PRG */
static const char *prog_name = "GEM";


/* a window of ours. x,y,w,h is what it shows of the GEM screen; drawing goes
 * to the pixmap, and to the window from there (surf_flush) */
enum { DIALOG, GWIN, MENU, POPUP };
struct surf {
	struct surf *next;
	int	kind, mapped;
	Window	win;
	Pixmap	pix;
	int	x, y, w, h;
	int	top;			/* a GEM window: the menu bar above it */
	int	dx0, dy0, dx1, dy1;	/* drawn, not shown yet (dx1 0: nothing) */
	struct gwin *g;
};
static struct surf *surfs;

/* a GEM window: cur is its outside, on the GEM screen */
struct gwin {
	int	used, kind, open;
	short	cur[4], full[4], prev[4];
	int	hpos, vpos, hsize, vsize;	/* the sliders, in thousandths */
	char	name[128], info[128];
	struct surf *s;
};
#define NWIN	16
static struct gwin wins[NWIN + 1];
static int top_win, draw_win;		/* the one last asked about for drawing */

#define MENU_H	19			/* the menu bar with its line */
#define BAR	18			/* a slider's width */
#define NAME	0x001
#define CLOSER	0x002
#define FULLER	0x004
#define MOVER	0x008
#define INFO	0x010
#define SIZER	0x020
#define UPARROW	0x040
#define DNARROW	0x080
#define VSLIDE	0x100
#define LFARROW	0x200
#define RTARROW	0x400
#define HSLIDE	0x800
#define HAS_TITLE(k)	((k) & (NAME | CLOSER | FULLER | MOVER))
#define HAS_RIGHT(k)	((k) & (UPARROW | DNARROW | VSLIDE | SIZER))
#define HAS_BOTTOM(k)	((k) & (LFARROW | RTARROW | HSLIDE))

/* ---- X --------------------------------------------------------------------- */

static int x_error(Display *d, XErrorEvent *e)
{
	char b[80];

	if (verbose) {
		XGetErrorText(d, e->error_code, b, sizeof b);
		say("X: %s (request %d)", b, e->request_code);
	}
	return 0;
}

static int x_gone(Display *d)
{
	(void) d;
	say("the X server is gone");
	raw_tty = 0;
	_exit(1);
}

static unsigned long colour(int r, int g, int b)
{
	Colormap cm = DefaultColormap(dpy, scr);
	XColor c, *all;
	int i, n, best = 0;
	long d, bd = -1;

	c.red = r * 65535L / 1000; c.green = g * 65535L / 1000; c.blue = b * 65535L / 1000;
	c.flags = DoRed | DoGreen | DoBlue;
	if (XAllocColor(dpy, cm, &c))
		return c.pixel;
	/* a full 8-bit map: the nearest there is */
	n = DisplayCells(dpy, scr);
	if (n > 256 || !(all = (XColor *)malloc(n * sizeof *all)))
		return r + g + b > 1500 ? WhitePixel(dpy, scr) : BlackPixel(dpy, scr);
	for (i = 0; i < n; i++)
		all[i].pixel = i;
	XQueryColors(dpy, cm, all, n);
	for (i = 0; i < n; i++) {
		long dr = ((long)all[i].red - c.red) >> 8, dg = ((long)all[i].green - c.green) >> 8,
		    db = ((long)all[i].blue - c.blue) >> 8;
		d = dr * dr + dg * dg + db * db;
		if (bd < 0 || d < bd)
			bd = d, best = i;
	}
	c = all[best];
	free(all);
	if (XAllocColor(dpy, cm, &c))
		return c.pixel;
	return best;
}

static void x_open(void)
{
	/* the VDI's colours by pen, as TOS sets them */
	static const short rgb[16][3] = {
		{ 1000, 1000, 1000 }, { 0, 0, 0 }, { 1000, 0, 0 }, { 0, 1000, 0 },
		{ 0, 0, 1000 }, { 0, 1000, 1000 }, { 1000, 1000, 0 }, { 1000, 0, 1000 },
		{ 733, 733, 733 }, { 533, 533, 533 }, { 667, 0, 0 }, { 0, 667, 0 },
		{ 0, 0, 667 }, { 0, 667, 667 }, { 667, 667, 0 }, { 667, 0, 667 }
	};
	int i;

	if (dpy)
		return;
	if (!(dpy = XOpenDisplay((char *)0))) {
		say("%s is a GEM program and needs X: no display %s", prog_name,
		    getenv("DISPLAY") ? getenv("DISPLAY") : "(DISPLAY is not set)");
		bye(1);
	}
	XSetErrorHandler(x_error);
	XSetIOErrorHandler(x_gone);
	scr = DefaultScreen(dpy);
	/* a window as large as the GEM screen has room for the window
	 * manager's frame, and the menu bar in it */
	sw = DisplayWidth(dpy, scr) - 16;
	sh = DisplayHeight(dpy, scr) - 40;
	{
		/* sp1's panel along the bottom stays on top: end above it */
		char name[32];
		Window pan, r;
		int x, y;
		unsigned int w, h, b, d;

		sprintf(name, "_TTPANEL_S%d", scr);
		pan = XGetSelectionOwner(dpy, XInternAtom(dpy, name, False));
		if (pan != None && XGetGeometry(dpy, pan, &r, &x, &y, &w, &h, &b, &d) &&
		    XTranslateCoordinates(dpy, pan, r, 0, 0, &x, &y, &r) &&
		    y - 40 >= 400 && y < sh + 40)
			sh = y - 40;
	}
	gc = XCreateGC(dpy, RootWindow(dpy, scr), 0, (XGCValues *)0);
	XSetGraphicsExposures(dpy, gc, False);
	wm_protocols = XInternAtom(dpy, "WM_PROTOCOLS", False);
	wm_delete = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
	for (i = 0; i < 16; i++)
		pen[i] = colour(rgb[i][0], rgb[i][1], rgb[i][2]);
}


/* ---- surfaces ------------------------------------------------------------- */

static struct surf *surf_new(int kind, int x, int y, int w, int h, const char *title, struct gwin *g)
{
	struct surf *s = (struct surf *)calloc(1, sizeof *s), *o;
	XSetWindowAttributes wa;
	XSizeHints sz;
	XWMHints wh;
	XClassHint ch;
	int rx = x, ry = y;
	Window up = RootWindow(dpy, scr);

	s->kind = kind; s->g = g;
	s->x = x; s->y = y; s->w = w; s->h = h;
	s->top = kind == GWIN && HAS_TITLE(g->kind) ? MENU_H : 0;
	if (kind == MENU && g)
		up = g->s->win;			/* in a window */
	wa.background_pixel = pen[0];
	wa.border_pixel = pen[1];
	wa.override_redirect = kind == POPUP;
	wa.save_under = kind == POPUP;
	s->win = XCreateWindow(dpy, up, rx, ry, w, h + s->top, kind == POPUP ? 1 : 0,
	    CopyFromParent, InputOutput, CopyFromParent,
	    CWBackPixel | CWBorderPixel | CWOverrideRedirect | CWSaveUnder, &wa);
	s->pix = XCreatePixmap(dpy, s->win, w, h, DefaultDepth(dpy, scr));
	XSetClipMask(dpy, gc, None);
	XSetFunction(dpy, gc, GXcopy);
	XSetForeground(dpy, gc, pen[0]);
	XFillRectangle(dpy, s->pix, gc, 0, 0, w, h);
	memset(&sz, 0, sizeof sz);
	sz.flags = PSize | PPosition | PMinSize;
	sz.x = rx; sz.y = ry; sz.width = w; sz.height = h + s->top;
	if (kind == GWIN && (g->kind & SIZER))
		sz.min_width = 100, sz.min_height = 80;
	else {
		sz.flags |= PMaxSize;
		sz.min_width = sz.max_width = w;
		sz.min_height = sz.max_height = h + s->top;
	}
	XSetWMNormalHints(dpy, s->win, &sz);
	wh.flags = InputHint | StateHint;
	wh.input = True;
	wh.initial_state = NormalState;
	XSetWMHints(dpy, s->win, &wh);
	ch.res_name = (char *)prog_name; ch.res_class = "Tosgem";
	XSetClassHint(dpy, s->win, &ch);
	XStoreName(dpy, s->win, title);
	XSetIconName(dpy, s->win, prog_name);
	if (kind == GWIN && !HAS_TITLE(g->kind)) {
		/* a strip or palette of the program's: a border, no title
		 * (Motif's hint, which most window managers know) */
		static long mh[5] = { 2, 0, 2, 0, 0 };
		Atom a = XInternAtom(dpy, "_MOTIF_WM_HINTS", False);

		XChangeProperty(dpy, s->win, a, a, 32, PropModeReplace, (unsigned char *)mh, 5);
	}
	XSetWMProtocols(dpy, s->win, &wm_delete, 1);
	if (kind == DIALOG)
		for (o = surfs; o; o = o->next)
			if (o->kind == GWIN) {
				XSetTransientForHint(dpy, s->win, o->win);
				break;
			}
	XSelectInput(dpy, s->win, ExposureMask | KeyPressMask | ButtonPressMask |
	    ButtonReleaseMask | PointerMotionMask | StructureNotifyMask | FocusChangeMask);
	s->next = surfs;
	surfs = s;
	return s;
}

static void surf_free(struct surf *s)
{
	struct surf **p, *o;

	for (o = surfs; s->kind == GWIN && o; o = o->next)
		if (o->kind == MENU && o->g == s->g) {
			surf_free(o);		/* its menu bar */
			break;
		}
	for (p = &surfs; *p; p = &(*p)->next)
		if (*p == s) {
			*p = s->next;
			break;
		}
	XDestroyWindow(dpy, s->win);
	XFreePixmap(dpy, s->pix);
	free(s);
}

static struct surf *surf_of(Window w)
{
	struct surf *s;

	for (s = surfs; s; s = s->next)
		if (s->win == w)
			return s;
	return 0;
}

static struct surf *surf_kind(int kind)
{
	struct surf *s;

	for (s = surfs; s; s = s->next)
		if (s->kind == kind)
			return s;
	return 0;
}

static void surf_show(struct surf *s, int x, int y, int w, int h)
{
	XSetClipMask(dpy, gc, None);
	XSetFunction(dpy, gc, GXcopy);
	XCopyArea(dpy, s->pix, s->win, gc, x, y, w, h, x, y + s->top);
}

/* what was drawn since the last time, onto the screen; the oldest first, so
 * that a dialog opened with a window comes on top of it */
static void flush1(struct surf *s)
{
	if (!s)
		return;
	flush1(s->next);
	if (!s->mapped) {
		if (s->dx1 == 0)
			return;			/* shown with its first contents */
		s->mapped = 1;
		XMapRaised(dpy, s->win);
	} else if (s->dx1)
		surf_show(s, s->dx0, s->dy0, s->dx1 - s->dx0, s->dy1 - s->dy0);
	s->dx1 = 0;
}

static void surf_flush(void)
{
	flush1(surfs);
}

/* ---- drawing --------------------------------------------------------------- */

/* where the drawing calls below go: a surface, and a clip in GEM's screen
 * coordinates. The callers' coordinates are GEM's too */
static struct { struct surf *s; int x0, y0, x1, y1; } D;

static void target(struct surf *s, int x, int y, int w, int h)
{
	XRectangle r;

	D.s = s;
	if (!s)
		return;
	D.x0 = x > s->x ? x : s->x;
	D.y0 = y > s->y ? y : s->y;
	D.x1 = x + w < s->x + s->w ? x + w : s->x + s->w;
	D.y1 = y + h < s->y + s->h ? y + h : s->y + s->h;
	if (D.x1 <= D.x0 || D.y1 <= D.y0) {
		D.s = 0;
		return;
	}
	r.x = D.x0 - s->x; r.y = D.y0 - s->y;
	r.width = D.x1 - D.x0; r.height = D.y1 - D.y0;
	XSetClipRectangles(dpy, gc, 0, 0, &r, 1, YXBanded);
}

static void whole(struct surf *s)
{
	target(s, s->x, s->y, s->w, s->h);
}

/* x0,y0 to x1,y1 (outside) is about to be drawn: 0 when none of it shows */
static int damage(int x0, int y0, int x1, int y1)
{
	struct surf *s = D.s;

	if (!s)
		return 0;
	if (x0 < D.x0) x0 = D.x0;
	if (y0 < D.y0) y0 = D.y0;
	if (x1 > D.x1) x1 = D.x1;
	if (y1 > D.y1) y1 = D.y1;
	if (x1 <= x0 || y1 <= y0)
		return 0;
	x0 -= s->x; x1 -= s->x; y0 -= s->y; y1 -= s->y;
	if (s->dx1 == 0)
		s->dx0 = x0, s->dy0 = y0, s->dx1 = x1, s->dy1 = y1;
	else {
		if (x0 < s->dx0) s->dx0 = x0;
		if (y0 < s->dy0) s->dy0 = y0;
		if (x1 > s->dx1) s->dx1 = x1;
		if (y1 > s->dy1) s->dy1 = y1;
	}
	return 1;
}

/* the VDI's writing modes */
#define REPLACE	1
#define TRANS	2
#define XOR	3
#define ERASE	4

static void ink(int mode, int c)
{
	if (mode == XOR) {
		XSetFunction(dpy, gc, GXxor);
		XSetForeground(dpy, gc, pen[0] ^ pen[1]);
	} else {
		XSetFunction(dpy, gc, GXcopy);
		XSetForeground(dpy, gc, pen[c & 15]);
		XSetBackground(dpy, gc, pen[0]);
	}
}

static void box(int x, int y, int w, int h, int c)
{
	if (w <= 0 || h <= 0 || !damage(x, y, x + w, y + h))
		return;
	ink(REPLACE, c);
	XFillRectangle(dpy, D.s->pix, gc, x - D.s->x, y - D.s->y, w, h);
}

static void invert(int x, int y, int w, int h)
{
	if (w <= 0 || h <= 0 || !damage(x, y, x + w, y + h))
		return;
	ink(XOR, 1);
	XFillRectangle(dpy, D.s->pix, gc, x - D.s->x, y - D.s->y, w, h);
}

/* a frame of thickness t inside x,y,w,h */
static void frame(int x, int y, int w, int h, int t, int c)
{
	if (t <= 0)
		return;
	box(x, y, w, t, c);
	box(x, y + h - t, w, t, c);
	box(x, y + t, t, h - 2 * t, c);
	box(x + w - t, y + t, t, h - 2 * t, c);
}

/* one-plane data into a bitmap on the server */
static Pixmap bitmap(const unsigned char *data, int stride, int sx, int sy, int w, int h)
{
	static GC g1;
	Pixmap m = XCreatePixmap(dpy, RootWindow(dpy, scr), w, h, 1);
	XImage *im = XCreateImage(dpy, DefaultVisual(dpy, scr), 1, XYBitmap, 0, (char *)data,
	    stride * 8, sy + h, 16, stride);

	if (!g1) {
		g1 = XCreateGC(dpy, m, 0, (XGCValues *)0);
		XSetForeground(dpy, g1, 1);
		XSetBackground(dpy, g1, 0);
	}
	im->byte_order = im->bitmap_bit_order = MSBFirst;
	XPutImage(dpy, m, g1, im, sx, sy, 0, 0, w, h);
	im->data = 0;
	XDestroyImage(im);
	return m;
}

/* fill through the bitmap m, its corner at ox,oy: set points in fg, and in
 * mode REPLACE the others in bg */
static void through(Pixmap m, int ox, int oy, int x, int y, int w, int h, int mode, int fg, int bg)
{
	ink(mode, fg);
	if (mode != XOR)
		XSetBackground(dpy, gc, pen[bg & 15]);
	XSetStipple(dpy, gc, m);
	XSetTSOrigin(dpy, gc, ox - D.s->x, oy - D.s->y);
	XSetFillStyle(dpy, gc, mode == REPLACE ? FillOpaqueStippled : FillStippled);
	XFillRectangle(dpy, D.s->pix, gc, x - D.s->x, y - D.s->y, w, h);
	XSetFillStyle(dpy, gc, FillSolid);
}

/* one-plane data, stride bytes a line (even), from sx,sy in it */
static void bits(int x, int y, int w, int h, const unsigned char *data, int stride, int sx, int sy,
    int mode, int fg, int bg)
{
	Pixmap m;
	unsigned char *inv = 0;

	if (w <= 0 || h <= 0 || !damage(x, y, x + w, y + h))
		return;
	if (mode == ERASE) {		/* the clear points, in bg */
		long i, n = (long)stride * (sy + h);

		inv = (unsigned char *)malloc(n);
		for (i = 0; i < n; i++)
			inv[i] = ~data[i];
		data = inv; mode = TRANS; fg = bg;
	}
	m = bitmap(data, stride, sx, sy, w, h);
	through(m, x, y, x, y, w, h, mode, fg, bg);
	XFreePixmap(dpy, m);
	if (inv)
		free(inv);
}

/* a VDI fill: interior (0 hollow 1 solid 2 pattern 3 hatch 4 user), style */
static unsigned short user_pat[16];

static void fill(int x, int y, int w, int h, int inter, int style, int c, int mode)
{
	static Pixmap cache[5][25];
	const unsigned short *p = user_pat;
	int n = 16, i;
	unsigned short pat[16];

	if (w <= 0 || h <= 0)
		return;
	if (inter == 2 && style >= 1 && style <= 8) {
		p = dither + 4 * (style - 1); n = 4;
		if (style == 8)
			inter = 1;
	} else if (inter == 2 && style <= 24 && style > 8)
		p = oempat + 8 * (style - 9), n = 8;
	else if (inter == 3 && style >= 1 && style <= 6)
		p = hatch0 + 8 * (style - 1), n = 8;
	else if (inter == 3 && style <= 12 && style > 6)
		p = hatch1 + 16 * (style - 7);
	else if (inter != 4 && inter != 0)
		inter = 1;
	if (inter == 0 || inter == 1) {
		if (mode == XOR) {
			if (inter)
				invert(x, y, w, h);
		} else if (inter == 0) {
			if (mode == REPLACE)
				box(x, y, w, h, 0);
		} else if (mode != ERASE)
			box(x, y, w, h, c);
		return;
	}
	if (!damage(x, y, x + w, y + h))
		return;
	for (i = 0; i < 16; i++) {
		pat[i] = p[i % n];
		if (mode == ERASE)
			pat[i] = ~pat[i];
	}
	if (mode == ERASE || inter == 4) {
		Pixmap m = bitmap((unsigned char *)pat, 2, 0, 0, 16, 16);
		through(m, 0, 0, x, y, w, h, mode == ERASE ? TRANS : mode, c, 0);
		XFreePixmap(dpy, m);
		return;
	}
	if (!cache[inter][style])
		cache[inter][style] = bitmap((unsigned char *)pat, 2, 0, 0, 16, 16);
	through(cache[inter][style], 0, 0, x, y, w, h, mode, c, 0);
}

struct font { const unsigned char *d; int w, h, top, half, ascent, bottom, point; };
static const struct font fonts[3] = {
	{ font6x6, 6, 6, 4, 3, 4, 1, 8 },
	{ font8x8, 8, 8, 6, 4, 6, 1, 9 },
	{ font8x16, 8, 16, 13, 8, 11, 2, 10 },
};
#define SYSFONT	(&fonts[2])

/* effects: 1 bold 2 light 4 slanted 8 underlined */
static void text_in(const struct font *f, int x, int y, const char *t, int n, int mode, int fg, int bg, int eff)
{
	static unsigned char b[(256 + 4) * 16];
	int i, r, st, w = n * f->w, k;

	if (n > 255)
		n = 255, w = n * f->w;
	if (n <= 0 || !D.s || x >= D.x1 || y >= D.y1 || y + f->h <= D.y0 || x + w + 8 <= D.x0)
		return;
	st = ((w + 15 + 16) >> 4) * 2;
	memset(b, 0, st * f->h);
	for (r = 0; r < f->h; r++) {
		unsigned char *q = b + r * st;

		for (i = 0; i < n; i++) {
			int v = f->d[((unsigned char)t[i]) * f->h + r], px = i * f->w;

			q[px >> 3] |= v >> (px & 7);
			if (px & 7)
				q[(px >> 3) + 1] |= (v << (8 - (px & 7))) & 0xff;
		}
		if (eff & 8 && r == f->h - 1 - (f->h > 8))
			for (i = 0; i < w; i++)
				q[i >> 3] |= 0x80 >> (i & 7);
		if (eff & 1)
			for (i = st - 1; i >= 0; i--)
				q[i] |= (q[i] >> 1) | (i ? (q[i - 1] & 1) << 7 : 0);
		if (eff & 4)
			for (k = (f->h - 1 - r) / 4; k > 0; k--)
				for (i = st - 1; i >= 0; i--)
					q[i] = (q[i] >> 1) | (i ? (q[i - 1] & 1) << 7 : 0);
		if (eff & 2)
			for (i = 0; i < st; i++)
				q[i] &= r & 1 ? 0x55 : 0xaa;
	}
	bits(x, y, w + (eff & 4 ? f->h / 4 : 0) + (eff & 1), f->h, b, st, 0, 0, mode, fg, bg);
}

static void text(int x, int y, const char *t, int n, int c)
{
	text_in(SYSFONT, x, y, t, n, TRANS, c, 0, 0);
}

/* ---- resources ---------------------------------------------------------------- */

#define RH(n)	(W(rsc + 2 * (n)) & 0xffff)	/* the header's words */
enum { R_OBJ = 1, R_TED, R_ICON, R_BIT, R_FRSTR, R_STR, R_IMG, R_FRIMG, R_TRINDEX,
	R_NOBS, R_NTREE, R_NTED, R_NIB, R_NBB, R_NSTR, R_NIMG, R_SIZE };

/* a character position (low byte) with pixels added (high byte) */
static int chpos(int v, int cell, int full)
{
	int c = v & 0xff, p = v >> 8;

	if (full && c == 80 && cell == GW)
		return sw;
	return c * cell + (p > 128 ? p - 256 : p);
}

static void ob_fix(unsigned char *o)
{
	W(o + 16) = chpos(W(o + 16) & 0xffff, GW, 0);
	W(o + 18) = chpos(W(o + 18) & 0xffff, GH, 0);
	W(o + 20) = chpos(W(o + 20) & 0xffff, GW, 1);
	W(o + 22) = chpos(W(o + 22) & 0xffff, GH, 0);
}

static void fixl(unsigned char *p)
{
	if (L(p) != -1)
		L(p) += (long)rsc;
}

static int rsrc_load(const char *name)
{
	char u[1100], dir[1100], *q;
	const char *base;
	struct stat st;
	int fd, i, n;
	unsigned char *o;

	unix_name(name, u, sizeof u);
	if (stat(u, &st) != 0) {
		/* beside the program, as shel_find looks */
		for (base = name + strlen(name); base > name && base[-1] != '\\' && base[-1] != ':'; base--)
			;
		strcpy(dir, prog_path);
		if ((q = strrchr(dir, '\\')) != 0)
			q[1] = 0;
		strcat(dir, base);
		unix_name(dir, u, sizeof u);
	}
	if ((fd = open(u, O_RDONLY)) < 0)
		return 0;
	fstat(fd, &st);
	if (st.st_size < 36 || !(rsc = malloc(st.st_size)) || read(fd, rsc, st.st_size) != st.st_size) {
		close(fd);
		return 0;
	}
	close(fd);
	for (i = 0, o = rsc + RH(R_TRINDEX); i < RH(R_NTREE); i++, o += 4)
		fixl(o);
	for (i = 0, o = rsc + RH(R_TED); i < RH(R_NTED); i++, o += 28)
		fixl(o), fixl(o + 4), fixl(o + 8);
	for (i = 0, o = rsc + RH(R_ICON); i < RH(R_NIB); i++, o += 34)
		fixl(o), fixl(o + 4), fixl(o + 8);
	for (i = 0, o = rsc + RH(R_BIT); i < RH(R_NBB); i++, o += 14)
		fixl(o);
	for (i = 0, o = rsc + RH(R_FRSTR); i < RH(R_NSTR); i++, o += 4)
		fixl(o);
	for (i = 0, o = rsc + RH(R_FRIMG); i < RH(R_NIMG); i++, o += 4)
		fixl(o);
	for (i = 0, o = rsc + RH(R_OBJ); i < RH(R_NOBS); i++, o += 24) {
		ob_fix(o);
		n = W(o + 6) & 0xff;
		if (n != 20 && n != 25 && n != 27)	/* not a box: ob_spec points */
			fixl(o + 12);
	}
	/* the program may read these itself */
	L((char *)rsc_global + 10) = (long)(rsc + RH(R_TRINDEX));
	L((char *)rsc_global + 14) = (long)rsc;
	W((char *)rsc_global + 18) = RH(R_SIZE);
	return 1;
}

static long rsrc_gaddr(int type, int i)
{
	long tree;

	if (!rsc_global || !(tree = L((char *)rsc_global + 10)) || !rsc)
		return 0;
	switch (type) {
	case 0:	 return L(tree + 4 * i);
	case 1:	 return (long)rsc + RH(R_OBJ) + 24L * i;
	case 2: case 8:	 return (long)rsc + RH(R_TED) + 28L * i;
	case 9:	 return (long)rsc + RH(R_TED) + 28L * i + 4;
	case 10: return (long)rsc + RH(R_TED) + 28L * i + 8;
	case 3: case 11: return (long)rsc + RH(R_ICON) + 34L * i;
	case 12: return (long)rsc + RH(R_ICON) + 34L * i + 4;
	case 13: return (long)rsc + RH(R_ICON) + 34L * i + 8;
	case 4: case 14: return (long)rsc + RH(R_BIT) + 14L * i;
	case 5:	 return L(rsc + RH(R_FRSTR) + 4L * i);
	case 6:	 return L(rsc + RH(R_FRIMG) + 4L * i);
	case 7:	 return (long)rsc + RH(R_OBJ) + 24L * i + 12;
	case 15: return (long)rsc + RH(R_FRSTR) + 4L * i;
	case 16: return (long)rsc + RH(R_FRIMG) + 4L * i;
	}
	return 0;
}


#include "gemaes.c"
#include "gemvdi.c"

static long gem_trap(long d0, long d1)
{
	switch (d0 & 0xffff) {
	case 0xc8: case 0xc9:
		aes((unsigned char *)d1);
		return 0;
	case 0x73:
		vdi((unsigned char *)d1);
		return 0;
	case 0xfffe:			/* vq_gdos: unchanged means there is none */
		return gdos ? 0x5f46534dL : d0;		/* _FSM; the cookie says Speedo */
	}
	if (verbose)
		say("trap #2 with d0 = 0x%lx", d0);
	return d0;
}

static void gem_init(const char *prog)
{
	char cwd[1024], *p;
	int i;

	cwd[0] = 0;
	if (prog[0] != '/' && getcwd(cwd, sizeof cwd - 1))
		strcat(cwd, "/");
	while (prog[0] == '.' && prog[1] == '/')
		prog += 2;
	sprintf(prog_path, "C:%.*s%.*s", 800, cwd, 250, prog);
	for (p = prog_path; *p; p++)
		if (*p == '/')
			*p = '\\';
	p = strrchr(prog_path, '\\');
	prog_name = strdup(p ? p + 1 : prog_path);
	for (i = 0; prog_name[i]; i++)
		if (prog_name[i] == '.')
			((char *)prog_name)[i] = 0;
}
