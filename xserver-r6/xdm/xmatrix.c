/*
 * xmatrix.c - a "Matrix" screen saver for X on Atari System V
 *
 *	xmatrix		wait for the X server's screen saver and show falling
 *			green characters while it is on (the session starts it)
 *	xmatrix -now	show it at once, until a key, click or mouse move
 *
 * Our X servers (Xatw, Xnova, the stock X11R4 server) have no screen
 * saver extension, so xmatrix uses what the core protocol gives: it asks
 * the server not to blank but to cover the screen with its own saver window
 * (XSetScreenSaver: DontPreferBlanking, AllowExposures, no cycling), and
 * watches the root window for that window to be created (its id is the
 * server's own, not any client's). It draws straight into that window: the
 * server keeps its saver window above every client's (dix RealChildHead),
 * so a window of xmatrix's own would sit underneath it. The server destroys
 * its window at the first key or mouse move, and xmatrix stops. The time
 * before it starts stays the server's: xset s SECONDS.
 *
 * Part of the Atari System V service pack (sp1): GPL version 2, see
 * ../../LICENSE.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/types.h>
#include <sys/time.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#define TICK_MS		100		/* one step of the animation */
#define GAP		2		/* rain in every GAP-th column only */
/* made by the server itself: client field 0 (bits 22-28; the server also
 * sets 0x20000000 on ids it makes up, so that bit is not looked at) */
#define SERVER_ID(w)	(((w) & 0x1FC00000L) == 0)

/* what falls: half-width katakana and digits when the server has a
 * JIS X 0201 font (R6.3's misc fonts do), else Latin capitals */
static const char latin[] =
	"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ@#$%&*+=<>|:;?";
static const char kana[] =
	"\246\261\262\263\264\265\266\267\270\271\272\273\274\275\276\277"
	"\300\301\302\303\304\305\306\307\310\311\312\313\314\315\316\317"
	"\320\321\322\323\324\325\326\327\330\331\332\333\334\335"
	"0123456789:=*+<>|";
static const char *glyphs = latin;
static int nglyphs = sizeof latin - 1;

static Display *dpy;
static Window root, win;
static Window draw;			/* where the characters go */
static int dx, dy;			/* the screen's 0,0 in it */
static int sw, sh, cw, ch, asc, cols, rows;
static GC gc_head, gc_body, gc_dim, gc_black;
static char *cell;			/* the character in each cell */
static struct drop {
	int head;			/* row of the bright head, -1 idle */
	int len;			/* rows of trail */
	int every, wait;		/* steps once in so many ticks */
	int dim;			/* the darker green */
} *drop;

/* a colour: allocated if it can be, else the nearest in the colormap
 * (an 8-bit screen's shared map is often full) */
static unsigned long
colour(const char *name)
{
	Colormap cm = DefaultColormap(dpy, DefaultScreen(dpy));
	XColor want, *all;
	int n, i, best = 0;
	long d, bestd = -1;

	if (!XParseColor(dpy, cm, name, &want))
		return WhitePixel(dpy, DefaultScreen(dpy));
	if (XAllocColor(dpy, cm, &want))
		return want.pixel;
	n = DisplayCells(dpy, DefaultScreen(dpy));
	if (n > 4096)
		n = 4096;
	all = (XColor *)malloc(n * sizeof *all);
	if (!all)
		return WhitePixel(dpy, DefaultScreen(dpy));
	for (i = 0; i < n; i++)
		all[i].pixel = i;
	XQueryColors(dpy, cm, all, n);
	for (i = 0; i < n; i++) {
		long r = ((long)all[i].red - want.red) >> 8;
		long g = ((long)all[i].green - want.green) >> 8;
		long b = ((long)all[i].blue - want.blue) >> 8;

		d = r * r + g * g * 2 + b * b;	/* (green counts most here) */
		if (bestd < 0 || d < bestd) {
			bestd = d;
			best = i;
		}
	}
	free(all);
	return (unsigned long)best;
}

static GC
gc_for(XFontStruct *f, unsigned long fg)
{
	XGCValues v;

	v.foreground = fg;
	v.background = BlackPixel(dpy, DefaultScreen(dpy));
	v.font = f->fid;
	v.graphics_exposures = False;
	return XCreateGC(dpy, win, GCForeground | GCBackground | GCFont |
	    GCGraphicsExposures, &v);
}

static void
setup(void)
{
	XSetWindowAttributes a;
	XFontStruct *f;
	/* the first two are katakana fonts (JIS X 0201) */
	static const char *fonts[] = {
		"-sony-fixed-medium-r-normal--16-*-*-*-*-*-jisx0201.1976-0",
		"-misc-fixed-medium-r-normal--14-*-*-*-*-*-jisx0201.1976-0",
		"9x15bold", "9x15", "fixed", 0 };
	int i;

	sw = DisplayWidth(dpy, DefaultScreen(dpy));
	sh = DisplayHeight(dpy, DefaultScreen(dpy));
	a.override_redirect = True;
	a.background_pixel = BlackPixel(dpy, DefaultScreen(dpy));
	a.event_mask = KeyPressMask | ButtonPressMask | PointerMotionMask |
	    VisibilityChangeMask | ExposureMask;
	win = XCreateWindow(dpy, root, 0, 0, sw, sh, 0, CopyFromParent,
	    InputOutput, CopyFromParent, CWOverrideRedirect | CWBackPixel |
	    CWEventMask, &a);
	for (i = 0, f = 0; fonts[i] && !f; i++) {
		f = XLoadQueryFont(dpy, fonts[i]);
		if (f && i < 2) {
			if (f->min_byte1 == 0 && f->max_byte1 == 0 &&
			    f->max_char_or_byte2 >= 0xDD) {
				glyphs = kana;
				nglyphs = sizeof kana - 1;
			} else {
				XFreeFont(dpy, f);
				f = 0;
			}
		}
	}
	if (!f) {
		fprintf(stderr, "xmatrix: no font\n");
		exit(1);
	}
	cw = f->max_bounds.width;
	asc = f->ascent;
	ch = f->ascent + f->descent;
	cols = sw / (cw * GAP);
	rows = sh / ch + 1;
	gc_head = gc_for(f, colour("#d8ffd8"));
	gc_body = gc_for(f, colour("#00d000"));
	gc_dim = gc_for(f, colour("#007000"));
	gc_black = gc_for(f, BlackPixel(dpy, DefaultScreen(dpy)));
	cell = (char *)malloc(cols * rows);
	drop = (struct drop *)malloc(cols * sizeof *drop);
	if (!cell || !drop)
		exit(1);
	/* an invisible pointer over the saver */
	{
		Pixmap p = XCreatePixmap(dpy, win, 1, 1, 1);
		XColor c;
		Cursor cur;

		c.red = c.green = c.blue = 0;
		cur = XCreatePixmapCursor(dpy, p, p, &c, &c, 0, 0);
		XDefineCursor(dpy, win, cur);
		XFreePixmap(dpy, p);
	}
}

static void put(GC, int, int, char);

static void
start(void)
{
	int i;

	memset(cell, ' ', cols * rows);
	for (i = 0; i < cols; i++)
		drop[i].head = -1;
	if (draw == win)
		XMapRaised(dpy, win);
	XClearWindow(dpy, draw);
}

/* everything again (after an exposure, or the window moved) */
static void
redraw(void)
{
	int x, y;

	XClearWindow(dpy, draw);
	for (y = 0; y < rows; y++)
		for (x = 0; x < cols; x++)
			if (cell[y * cols + x] != ' ')
				put(gc_body, x, y, cell[y * cols + x]);
}

static void
put(GC gc, int x, int y, char c)
{
	XDrawImageString(dpy, draw, gc, x * cw * GAP + dx, y * ch + asc + dy, &c, 1);
}

/* one tick: the drops that are due move down a row */
static void
step(void)
{
	int i, t;

	for (i = 0; i < cols; i++) {
		struct drop *d = &drop[i];

		if (d->head < 0) {
			if (rand() % 60)
				continue;
			d->head = 0;
			d->len = 6 + rand() % (rows / 2 + 1);
			d->every = 1 + rand() % 3;
			d->wait = 0;
			d->dim = rand() % 3 == 0;
		}
		if (d->wait-- > 0)
			continue;
		d->wait = d->every - 1;
		/* the old head turns green */
		if (d->head - 1 >= 0 && d->head - 1 < rows)
			put(d->dim ? gc_dim : gc_body, i, d->head - 1,
			    cell[(d->head - 1) * cols + i]);
		/* a new head */
		if (d->head < rows) {
			char c = glyphs[rand() % nglyphs];

			cell[d->head * cols + i] = c;
			put(gc_head, i, d->head, c);
		}
		/* now and then one in the trail changes */
		t = d->head - 2 - rand() % (d->len + 1);
		if (t >= 0 && t < rows && t > d->head - d->len && rand() % 8 == 0) {
			char c = glyphs[rand() % nglyphs];

			cell[t * cols + i] = c;
			put(d->dim ? gc_dim : gc_body, i, t, c);
		}
		/* the tail goes */
		t = d->head - d->len;
		if (t >= 0 && t < rows) {
			cell[t * cols + i] = ' ';
			put(gc_black, i, t, ' ');
		}
		if (++d->head - d->len >= rows)
			d->head = -1;
	}
	/* wait for the server to draw it all: the R6 server reads the mouse
	 * and keyboard only when no client has requests waiting, so steps
	 * queued faster than it draws (a TT takes longer than a tick) would
	 * shut input out, and the saver could not be ended */
	XSync(dpy, False);
}

/* wait up to one tick for an event; 1 if there is one */
static int
pending(void)
{
	struct timeval tv;
	fd_set fds;

	if (XPending(dpy))
		return 1;
	FD_ZERO(&fds);
	FD_SET(ConnectionNumber(dpy), &fds);
	tv.tv_sec = 0;
	tv.tv_usec = TICK_MS * 1000L;
	return select(ConnectionNumber(dpy) + 1, &fds, (fd_set *)0,
	    (fd_set *)0, &tv) > 0 && XPending(dpy);
}

/* -now: until the first key, click or move */
static void
now(void)
{
	XEvent ev;
	int moves = 0;

	start();
	XGrabKeyboard(dpy, win, True, GrabModeAsync, GrabModeAsync, CurrentTime);
	for (;;) {
		while (pending()) {
			XNextEvent(dpy, &ev);
			if (ev.type == KeyPress || ev.type == ButtonPress ||
			    (ev.type == MotionNotify && ++moves > 3))
				return;
			if (ev.type == VisibilityNotify &&
			    ev.xvisibility.state != VisibilityUnobscured)
				XRaiseWindow(dpy, win);
		}
		step();
	}
}

/* X errors are expected: the saver window can be gone between a draw and
 * the DestroyNotify that says so */
static int
quiet(Display *d, XErrorEvent *e)
{
	return 0;
}

/* the session's saver: drawn into the server's saver window while it exists */
static void
daemon_loop(int secs)
{
	int timeout, interval, blank, expose, ticks = 0;
	Window saver = None, child;
	XEvent ev;

	XSetErrorHandler(quiet);
	XGetScreenSaver(dpy, &timeout, &interval, &blank, &expose);
	/* -t: this idle time, not the server's (xset s would do, and costs
	 * a second of a TT's login) */
	if (secs > 0)
		timeout = secs;
	/* (cycling would have the server clear and move its window) */
	XSetScreenSaver(dpy, timeout, 0, DontPreferBlanking, AllowExposures);
	XSelectInput(dpy, root, SubstructureNotifyMask);
	for (;;) {
		if (saver == None) {
			XNextEvent(dpy, &ev);
		} else if (pending()) {
			XNextEvent(dpy, &ev);
		} else {
			/* now and then: has the window moved (a cycle
			 * someone else turned on)? */
			if (++ticks % 64 == 0) {
				int rx, ry;

				if (XTranslateCoordinates(dpy, saver, root, 0, 0,
				    &rx, &ry, &child) && (-rx != dx || -ry != dy)) {
					dx = -rx;
					dy = -ry;
					redraw();
				}
			}
			step();
			continue;
		}
		switch (ev.type) {
		case CreateNotify:
			if (saver == None && SERVER_ID(ev.xcreatewindow.window) &&
			    ev.xcreatewindow.override_redirect &&
			    ev.xcreatewindow.x <= 0 && ev.xcreatewindow.y <= 0 &&
			    ev.xcreatewindow.x + ev.xcreatewindow.width >= sw &&
			    ev.xcreatewindow.y + ev.xcreatewindow.height >= sh) {
				saver = ev.xcreatewindow.window;
				draw = saver;
				dx = -ev.xcreatewindow.x;
				dy = -ev.xcreatewindow.y;
				/* black, over the server's logo */
				XSetWindowBackground(dpy, saver,
				    BlackPixel(dpy, DefaultScreen(dpy)));
				XSelectInput(dpy, saver, ExposureMask);
				start();
			}
			break;
		case DestroyNotify:
			if (saver != None && ev.xdestroywindow.window == saver) {
				saver = None;
				draw = win;
				dx = dy = 0;
			}
			break;
		case Expose:
			if (saver != None && ev.xexpose.window == saver &&
			    ev.xexpose.count == 0)
				redraw();
			break;
		}
	}
}

int
main(int argc, char **argv)
{
	if (!(dpy = XOpenDisplay((char *)0))) {
		fprintf(stderr, "xmatrix: cannot open the display\n");
		return 1;
	}
	root = DefaultRootWindow(dpy);
	/* a screen saver gives way to everything else (a MOD player mixing,
	 * a compile): the X server's drawing for it then waits too */
	nice(10);
	srand((unsigned)time((time_t *)0));
	setup();
	draw = win;
	if (argc > 1 && strcmp(argv[1], "-now") == 0)
		now();
	else if (argc == 3 && strcmp(argv[1], "-t") == 0 && atoi(argv[2]) > 0)
		daemon_loop(atoi(argv[2]));
	else if (argc > 1) {
		fprintf(stderr, "usage: xmatrix [-now | -t SECONDS]\n");
		return 2;
	} else
		daemon_loop(0);
	XCloseDisplay(dpy);
	return 0;
}
