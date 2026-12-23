/*
 * gem.c - the AES and the VDI (trap #2) for tosrun, on X: every GEM window
 * is an X window of its own. Design: ../doc/gem-layer.md. Included by
 * tosrun.c when it is built as tosgem (-DGEM).
 *
 * This is the first step: start-up, resources, form_alert.
 */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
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

/* a window of ours: GEM's screen rectangle x,y,w,h; what is drawn goes to
 * the pixmap, and to the window from there */
struct surf {
	Window	win;
	Pixmap	pix;
	int	x, y, w, h;
};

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
	sw = DisplayWidth(dpy, scr);
	sh = DisplayHeight(dpy, scr);
	gc = XCreateGC(dpy, RootWindow(dpy, scr), 0, (XGCValues *)0);
	XSetGraphicsExposures(dpy, gc, False);
	wm_protocols = XInternAtom(dpy, "WM_PROTOCOLS", False);
	wm_delete = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
	for (i = 0; i < 16; i++)
		pen[i] = colour(rgb[i][0], rgb[i][1], rgb[i][2]);
}

/* x, y -1: where the window manager likes */
static void surf_open(struct surf *s, int x, int y, int w, int h, const char *title)
{
	XSizeHints sz;
	XWMHints wh;
	XClassHint ch;

	s->x = x < 0 ? 0 : x; s->y = y < 0 ? 0 : y; s->w = w; s->h = h;
	s->win = XCreateSimpleWindow(dpy, RootWindow(dpy, scr), s->x, s->y, w, h, 0, pen[1], pen[0]);
	s->pix = XCreatePixmap(dpy, s->win, w, h, DefaultDepth(dpy, scr));
	XSetForeground(dpy, gc, pen[0]);
	XFillRectangle(dpy, s->pix, gc, 0, 0, w, h);
	memset(&sz, 0, sizeof sz);
	sz.flags = PMinSize | PMaxSize | PSize | (x < 0 ? 0 : PPosition);
	sz.x = s->x; sz.y = s->y;
	sz.width = sz.min_width = sz.max_width = w;
	sz.height = sz.min_height = sz.max_height = h;
	XSetWMNormalHints(dpy, s->win, &sz);
	wh.flags = InputHint | StateHint;
	wh.input = True;
	wh.initial_state = NormalState;
	XSetWMHints(dpy, s->win, &wh);
	ch.res_name = (char *)prog_name; ch.res_class = "Tosgem";
	XSetClassHint(dpy, s->win, &ch);
	XStoreName(dpy, s->win, title);
	XSetWMProtocols(dpy, s->win, &wm_delete, 1);
	XSelectInput(dpy, s->win, ExposureMask | KeyPressMask | ButtonPressMask |
	    ButtonReleaseMask | PointerMotionMask | StructureNotifyMask);
}

static void surf_show(struct surf *s, int x, int y, int w, int h)
{
	XCopyArea(dpy, s->pix, s->win, gc, x, y, w, h, x, y);
}

static void surf_close(struct surf *s)
{
	XDestroyWindow(dpy, s->win);
	XFreePixmap(dpy, s->pix);
	XSync(dpy, False);
}

/* ---- drawing, in a surface's own coordinates -------------------------------- */

static void box(struct surf *s, int x, int y, int w, int h, int c)
{
	XSetForeground(dpy, gc, pen[c & 15]);
	XFillRectangle(dpy, s->pix, gc, x, y, w, h);
}

/* a frame of thickness t inside x,y,w,h */
static void frame(struct surf *s, int x, int y, int w, int h, int t, int c)
{
	box(s, x, y, w, t, c);
	box(s, x, y + h - t, w, t, c);
	box(s, x, y, t, h, c);
	box(s, x + w - t, y, t, h, c);
}

/* one-plane data, stride bytes a line (a multiple of 2), in two colours;
 * bg < 0: only where it is set */
static void bits(struct surf *s, int x, int y, int w, int h, const unsigned char *data, int stride,
    int fg, int bg)
{
	XImage *im = XCreateImage(dpy, DefaultVisual(dpy, scr), 1, bg < 0 ? XYBitmap : XYBitmap, 0,
	    (char *)data, w, h, 16, stride);

	if (!im)
		return;
	im->byte_order = im->bitmap_bit_order = MSBFirst;
	if (bg >= 0) {
		XSetForeground(dpy, gc, pen[fg & 15]);
		XSetBackground(dpy, gc, pen[bg & 15]);
		XPutImage(dpy, s->pix, gc, im, 0, 0, x, y, w, h);
	} else {
		Pixmap m = XCreatePixmap(dpy, s->win, w, h, 1);
		GC g1 = XCreateGC(dpy, m, 0, (XGCValues *)0);

		XSetForeground(dpy, g1, 1);
		XSetBackground(dpy, g1, 0);
		XPutImage(dpy, m, g1, im, 0, 0, 0, 0, w, h);
		XFreeGC(dpy, g1);
		XSetForeground(dpy, gc, pen[fg & 15]);
		XSetStipple(dpy, gc, m);
		XSetTSOrigin(dpy, gc, x, y);
		XSetFillStyle(dpy, gc, FillStippled);
		XFillRectangle(dpy, s->pix, gc, x, y, w, h);
		XSetFillStyle(dpy, gc, FillSolid);
		XFreePixmap(dpy, m);
	}
	im->data = 0;
	XDestroyImage(im);
}

static void text(struct surf *s, int x, int y, const char *t, int n, int fg, int bg)
{
	static unsigned char b[256 * GH];
	int i, r, st;

	if (n > 255)
		n = 255;
	if (n <= 0)
		return;
	st = (n + 1) & ~1;
	for (i = 0; i < n; i++)
		for (r = 0; r < GH; r++)
			b[r * st + i] = font8x16[((unsigned char)t[i]) * GH + r];
	bits(s, x, y, n * GW, GH, b, st, fg, bg);
}

/* ---- form_alert -------------------------------------------------------------- */

struct part { const char *s; int n; };

/* "[a|b|c]..." into parts; returns what follows the ] */
static const char *split(const char *p, struct part *v, int max, int *cnt)
{
	*cnt = 0;
	if (*p == '[')
		p++;
	while (*p) {
		const char *q = p;

		while (*q && *q != '|' && *q != ']')
			q++;
		if (*cnt < max) {
			v[*cnt].s = p;
			v[*cnt].n = q - p;
			++*cnt;
		}
		if (!*q)
			return q;
		p = q + 1;
		if (*q == ']')
			break;
	}
	return p;
}

static void alert_button(struct surf *s, int x, int y, int w, struct part *p, int def, int in)
{
	box(s, x - 3, y - 3, w + 6, GH + 10, 0);
	frame(s, x - (def ? 2 : 0), y - (def ? 2 : 0), w + (def ? 4 : 0), GH + 4 + (def ? 4 : 0), def ? 3 : 1, 1);
	box(s, x + 1, y + 1, w - 2, GH + 2, in);
	text(s, x + (w - p->n * GW) / 2, y + 2, p->s, p->n, in ? 0 : 1, in);
}

static int form_alert(int def, const char *a)
{
	struct part ic[1], ln[5], bt[3];
	int ni, nl, nb, i, w, h, tw = 0, bw = 0, bx, by, icon = 0, tx, hot = -1, in = -1, r = 0;
	struct surf s;
	XEvent e;

	a = split(a, ic, 1, &ni);
	a = split(a, ln, 5, &nl);
	split(a, bt, 3, &nb);
	if (nb == 0) {
		bt[0].s = "OK"; bt[0].n = 2; nb = 1;
	}
	if (ni && ic[0].n)
		icon = ic[0].s[0] - '0';
	for (i = 0; i < nl; i++)
		if (ln[i].n * GW > tw)
			tw = ln[i].n * GW;
	for (i = 0; i < nb; i++)
		if ((bt[i].n + 1) * GW > bw)
			bw = (bt[i].n + 1) * GW;
	tx = icon >= 1 && icon <= 3 ? 16 + 32 + 16 : 16;
	w = tx + tw + 16;
	if (w < nb * (bw + 16) + 16)
		w = nb * (bw + 16) + 16;
	h = 16 + (nl * GH > 32 ? nl * GH : 32) + 16;
	by = h;
	h += GH + 4 + 14;
	bx = (w - (nb * bw + (nb - 1) * 16)) / 2;

	surf_open(&s, (sw - w) / 2, (sh - h) / 2, w, h, prog_name);
	if (tx > 16)
		bits(&s, 16, 16, 32, 32, (const unsigned char *)alert_icon[icon - 1], 4, 1, 0);
	for (i = 0; i < nl; i++)
		text(&s, tx, 16 + i * GH, ln[i].s, ln[i].n, 1, 0);
	for (i = 0; i < nb; i++)
		alert_button(&s, bx + i * (bw + 16), by, bw, &bt[i], i + 1 == def, 0);
	XMapRaised(dpy, s.win);
	while (!r) {
		int over = -1, was = in;

		XNextEvent(dpy, &e);
		if (e.xany.window != s.win)
			continue;		/* the program is waiting for this one */
		switch (e.type) {
		case Expose:
			surf_show(&s, e.xexpose.x, e.xexpose.y, e.xexpose.width, e.xexpose.height);
			continue;
		case KeyPress: {
			KeySym k = XLookupKeysym(&e.xkey, 0);

			if ((k == XK_Return || k == XK_KP_Enter) && def >= 1 && def <= nb)
				r = def;
			continue;
		}
		case ClientMessage:
			/* closed by the window manager: as the default, or the
			 * last, which is where Cancel is */
			if ((Atom)e.xclient.data.l[0] == wm_delete)
				r = def >= 1 && def <= nb ? def : nb;
			continue;
		case ButtonPress: case ButtonRelease: case MotionNotify: {
			int mx = e.type == MotionNotify ? e.xmotion.x : e.xbutton.x;
			int my = e.type == MotionNotify ? e.xmotion.y : e.xbutton.y;

			if (my >= by && my < by + GH + 4)
				for (i = 0; i < nb; i++)
					if (mx >= bx + i * (bw + 16) && mx < bx + i * (bw + 16) + bw)
						over = i;
			if (e.type == ButtonPress && e.xbutton.button == 1)
				hot = over;
			in = hot >= 0 && over == hot ? hot : -1;
			if (e.type == ButtonRelease && e.xbutton.button == 1) {
				if (in >= 0)
					r = in + 1;
				hot = in = -1;
			}
			break;
		}
		default:
			continue;
		}
		if (in != was)
			for (i = 0; i < nb; i++)
				if (i == in || i == was) {
					alert_button(&s, bx + i * (bw + 16), by, bw, &bt[i], i + 1 == def, i == in);
					surf_show(&s, bx + i * (bw + 16) - 3, by - 3, bw + 6, GH + 10);
				}
	}
	surf_close(&s);
	return r;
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

/* ---- the AES -------------------------------------------------------------------- */

static void aes(unsigned char *pb)
{
	short *ctl = (short *)L(pb), *glob = (short *)L(pb + 4), *in = (short *)L(pb + 8),
	    *out = (short *)L(pb + 12);
	long *ain = (long *)L(pb + 16), *aout = (long *)L(pb + 20);
	int op = ctl[0];

	rsc_global = glob;
	if (verbose > 1)
		say("AES %d", op);
	switch (op) {
	case 10:			/* appl_init: AES 3.2, one program, id 0 */
		x_open();
		glob[0] = 0x0320; glob[1] = 1; glob[2] = 0;
		glob[10] = DefaultDepth(dpy, scr) >= 4 ? 4 : 1;	/* planes */
		out[0] = 0;
		return;
	case 19:			/* appl_exit */
		out[0] = 1;
		return;
	case 52:			/* form_alert */
		x_open();
		out[0] = form_alert(in[0], (char *)ain[0]);
		return;
	case 77:			/* graf_handle */
		out[0] = 1; out[1] = GW; out[2] = GH; out[3] = out[4] = 19;
		return;
	case 78:			/* graf_mouse */
		out[0] = 1;
		return;
	case 107:			/* wind_update */
		out[0] = 1;
		return;
	case 110:			/* rsrc_load */
		out[0] = rsrc_load((char *)ain[0]);
		if (verbose)
			say("rsrc_load %s: %s", (char *)ain[0], out[0] ? "ok" : "not found");
		return;
	case 111:			/* rsrc_free */
		free(rsc);
		rsc = 0;
		out[0] = 1;
		return;
	case 112:			/* rsrc_gaddr */
		aout[0] = rsrc_gaddr(in[0], in[1]);
		out[0] = aout[0] != 0;
		return;
	case 114:			/* rsrc_obfix */
		ob_fix((unsigned char *)ain[0] + 24 * in[0]);
		out[0] = 1;
		return;
	case 120:			/* shel_read: our own path, no arguments */
		strcpy((char *)ain[0], prog_path);
		memcpy((char *)ain[1], bp + 0x80, 128);
		if (((unsigned char *)ain[1])[0] == 127)
			((char *)ain[1])[0] = strlen((char *)bp + 0x81);
		out[0] = 1;
		return;
	case 125: {			/* shel_envrn: where to put it, "NAME=" */
		char *e = (char *)L(bp + 0x2c), *n = (char *)ain[1];

		L(ain[0]) = 0;
		for (; *e; e += strlen(e) + 1)
			if (strncmp(e, n, strlen(n)) == 0) {
				L(ain[0]) = (long)e + strlen(n);
				break;
			}
		out[0] = 1;
		return;
	}
	}
	if (verbose)
		say("AES %d not supported", op);
	if (ctl[2] > 0)
		out[0] = 0;
}

/* ---- the VDI -------------------------------------------------------------------- */

static void work_out(short *o, short *p)	/* v_opnvwk's answer */
{
	static const short dev[45] = {
		0, 0, 0, 372, 372, 3, 7, 0, 6, 8, 1, 24, 12, 16, 10,
		1, 2, 3, 4, 5, 6, 7, 8, 9, 10,			/* GDPs */
		3, 0, 3, 3, 3, 0, 3, 0, 3, 2,			/* their attributes */
		1, 1, 1, 0, 256, 2, 1, 1, 1, 2 };
	static const short pts[12] = { 5, 4, 7, 13, 1, 0, 40, 0, 15, 11, 120, 88 };

	memcpy(o, dev, sizeof dev);
	o[0] = sw - 1; o[1] = sh - 1;
	o[13] = 16;
	o[39] = 0;				/* any number of colours to mix */
	memcpy(p, pts, sizeof pts);
}

static void vdi(unsigned char *pb)
{
	short *c = (short *)L(pb), *in = (short *)L(pb + 4), *o = (short *)L(pb + 12), *po = (short *)L(pb + 16);
	int op = c[0];

	if (verbose > 1)
		say("VDI %d", op);
	c[2] = c[4] = 0;
	switch (op) {
	case 100:			/* v_opnvwk */
		x_open();
		work_out(o, po);
		c[2] = 6; c[4] = 45;
		c[6] = 2;
		return;
	case 101:			/* v_clsvwk */
		return;
	case 102:			/* vq_extnd */
		x_open();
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
			o[8] = 1; o[9] = 4;
			o[10] = 2; o[11] = 1; o[12] = 1; o[13] = 1;
			o[14] = 256; o[15] = -1;
			o[16] = 2; o[18] = 1;
		}
		c[2] = 6; c[4] = 45;
		return;
	case 21:			/* vst_font: the system font is all there is */
		o[0] = 1;
		c[4] = 1;
		return;
	case 107:			/* vst_point: it has one size */
		o[0] = 10;
		po[0] = 7; po[1] = 13; po[2] = GW; po[3] = GH;
		c[2] = 2; c[4] = 1;
		return;
	}
	if (verbose)
		say("VDI %d.%d not supported", op, c[5]);
}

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
		return d0;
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
