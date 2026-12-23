/*
 * ttlogout - the end of a session: Log out, Restart or Shut down.
 *
 *   ttlogout                    the dialog
 *   ttlogout -wait off|reboot   what the screen says while the system stops
 *
 * The panel's Log out button and twm's and JWM's menus start the dialog.
 * It ends the session by ending its window manager, whose pid Xsession
 * puts in TTPANEL_WM_PID. Only root can stop the system, so Restart and
 * Shut down first leave a word in ~/.ttlogout; xdm runs Xreset as root
 * when the session is over, and that does it. Both are offered on the
 * machine's own screen only (Xreset insists on that as well).
 *
 * Why it matters: plain "shutdown" stops at single-user mode with / and
 * /var mounted, and whoever switches off then gets a file system check at
 * the next start. This goes all the way down.
 *
 * -wait paints its words into the root window's background and leaves:
 * the X server, on its way out, keeps the picture when going-down exists
 * (Xreset makes it), since a graphics card's monitor never sees the
 * console's "System secured for powering down".
 *
 * Plain Xlib, drawn like ttpanel and atwconf.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/utsname.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

#define PAD	16
#define BTN_H	30
#define GAP	10

enum { C_FACE, C_LIGHT, C_SHADOW, C_DARK, C_TEXT, C_BLUE, C_WHITE, C_N };
static const char *cname[C_N] = {
	"#a8b4c4", "#dde4ee", "#6c7888", "#3c4450", "#101418", "#2e4a73", "#ffffff"
};
static unsigned long col[C_N];

enum { B_LOGOUT, B_REBOOT, B_OFF, B_CANCEL, B_N };
static const char *label[B_N] = { "Log out", "Restart", "Shut down", "Cancel" };
static int	bx[B_N], by, bw;
static int	here;			/* the machine's own screen */

static const char *line1 = "Programs still open are closed: save your work first.";

static Display	*dpy;
static int	scr;
static Drawable	cur;
static Window	win;
static GC	gc;
static XFontStruct *font, *bold, *big;
static int	win_w, win_h;

static void fg(int c) { XSetForeground(dpy, gc, col[c]); }
static void rect(int c, int x, int y, int w, int h) { fg(c); XFillRectangle(dpy, cur, gc, x, y, w, h); }
static void line(int c, int x0, int y0, int x1, int y1) { fg(c); XDrawLine(dpy, cur, gc, x0, y0, x1, y1); }

static void bevel(int x, int y, int w, int h, int sunk)
{
	int hi = sunk ? C_SHADOW : C_LIGHT, lo = sunk ? C_LIGHT : C_SHADOW;

	line(hi, x, y, x + w - 1, y);
	line(hi, x, y + 1, x + w - 2, y + 1);
	line(hi, x, y, x, y + h - 1);
	line(hi, x + 1, y, x + 1, y + h - 2);
	line(lo, x + 1, y + h - 1, x + w - 1, y + h - 1);
	line(lo, x + 2, y + h - 2, x + w - 1, y + h - 2);
	line(lo, x + w - 1, y + 1, x + w - 1, y + h - 1);
	line(lo, x + w - 2, y + 2, x + w - 2, y + h - 1);
}

static int text_w(XFontStruct *f, const char *s) { return XTextWidth(f, s, (int)strlen(s)); }

static void text(XFontStruct *f, int c, int x, int y, const char *s)
{
	XSetFont(dpy, gc, f->fid);
	fg(c);
	XDrawString(dpy, cur, gc, x, y + f->ascent, s, (int)strlen(s));
}

static XFontStruct *load(const char *a, const char *b)
{
	XFontStruct *f = XLoadQueryFont(dpy, a);

	if (f == NULL)
		f = XLoadQueryFont(dpy, b);
	if (f == NULL)
		f = XLoadQueryFont(dpy, "fixed");
	if (f == NULL)
		exit(1);
	return f;
}

/* the display is this machine's :0 */
static int local(void)
{
	const char *d = DisplayString(dpy), *c = strrchr(d, ':');
	struct utsname u;
	int n;

	if (c == NULL || c[1] != '0' || (c[2] != '\0' && c[2] != '.'))
		return 0;
	n = c - d;
	if (n == 0 || (n == 4 && !strncmp(d, "unix", 4)) || (n == 9 && !strncmp(d, "localhost", 9)) ||
	    (n == 9 && !strncmp(d, "127.0.0.1", 9)))
		return 1;
	return uname(&u) >= 0 && (int)strlen(u.nodename) == n && !strncmp(d, u.nodename, n);
}

static int off_limits(int i) { return !here && (i == B_REBOOT || i == B_OFF); }

static void button(int i, int sunk)
{
	int c = off_limits(i) ? C_SHADOW : C_TEXT;
	XFontStruct *f = i == B_LOGOUT ? bold : font;

	rect(C_FACE, bx[i], by, bw, BTN_H);
	bevel(bx[i], by, bw, BTN_H, sunk);
	text(f, c, bx[i] + (bw - text_w(f, label[i])) / 2 + sunk,
	     by + (BTN_H - f->ascent - f->descent) / 2 + sunk, label[i]);
}

static void draw(void)
{
	int i;

	cur = win;
	rect(C_FACE, 0, 0, win_w, win_h);
	bevel(0, 0, win_w, win_h, 0);
	text(big, C_TEXT, PAD, PAD, "End this session?");
	text(font, C_TEXT, PAD, PAD + big->ascent + big->descent + 8, line1);
	for (i = 0; i < B_N; i++)
		button(i, 0);
	XFlush(dpy);
}

static int hit(int x, int y)
{
	int i;

	if (y >= by && y < by + BTN_H)
		for (i = 0; i < B_N; i++)
			if (x >= bx[i] && x < bx[i] + bw && !off_limits(i))
				return i;
	return -1;
}

static void complain(const char *s)
{
	line1 = s;
	draw();
	XBell(dpy, 0);
	XFlush(dpy);
}

/* 0: could not (the dialog stays and says why) */
static int finish(int what)
{
	const char *s = getenv("TTPANEL_WM_PID"), *home = getenv("HOME");
	long pid = s ? atol(s) : 0;
	char path[1024];
	FILE *f;

	if (what == B_CANCEL)
		return 1;
	if (pid <= 1 || kill((pid_t)pid, 0) < 0) {
		complain("Cannot find this session's window manager: use its own menu.");
		return 0;
	}
	if (what != B_LOGOUT) {
		if (home == NULL || strlen(home) > sizeof path - 16) {
			complain("No home directory: log out, and shut down as root.");
			return 0;
		}
		sprintf(path, "%s/.ttlogout", home);
		unlink(path);
		if ((f = fopen(path, "w")) == NULL) {
			complain("Cannot write ~/.ttlogout: log out, and shut down as root.");
			return 0;
		}
		fprintf(f, "%s\n", what == B_OFF ? "off" : "reboot");
		if (fclose(f) != 0) {
			unlink(path);
			complain("Cannot write ~/.ttlogout: log out, and shut down as root.");
			return 0;
		}
	}
	kill((pid_t)pid, SIGTERM);
	return 1;
}

/* the words for the way down, as the root window's background */
static void wait_screen(int off)
{
	static const char *down[] = {
		"The disks are still being written. Wait two minutes, then switch off.",
		"The TT's own screen, if one is connected, says when it is done:",
		"System secured for powering down.", NULL };
	static const char *again[] = {
		"The system restarts by itself in a minute or two.", NULL };
	const char **t = off ? down : again, *head = off ? "Shutting down: do not switch off yet" : "Restarting";
	int w = DisplayWidth(dpy, scr), h = DisplayHeight(dpy, scr), y = h / 3;
	Pixmap p = XCreatePixmap(dpy, RootWindow(dpy, scr), w, h, DefaultDepth(dpy, scr));

	cur = p;
	rect(C_BLUE, 0, 0, w, h);
	text(big, C_WHITE, (w - text_w(big, head)) / 2, y, head);
	for (y += 2 * (big->ascent + big->descent); *t != NULL; t++, y += font->ascent + font->descent + 8)
		text(font, C_WHITE, (w - text_w(font, *t)) / 2, y, *t);
	XSetWindowBackgroundPixmap(dpy, RootWindow(dpy, scr), p);
	XClearWindow(dpy, RootWindow(dpy, scr));
	/* the colours and the picture stay when this program is gone */
	XSetCloseDownMode(dpy, RetainPermanent);
	XSync(dpy, False);
}

int main(int argc, char **argv)
{
	XSetWindowAttributes wa;
	XColor xc;
	XEvent ev;
	int i, w, pressed = -1;

	if ((dpy = XOpenDisplay(NULL)) == NULL) {
		fprintf(stderr, "ttlogout: cannot open the display\n");
		return 1;
	}
	scr = DefaultScreen(dpy);
	for (i = 0; i < C_N; i++) {
		col[i] = (i == C_WHITE || i == C_LIGHT || i == C_FACE) ? WhitePixel(dpy, scr) : BlackPixel(dpy, scr);
		if (XParseColor(dpy, DefaultColormap(dpy, scr), cname[i], &xc) &&
		    XAllocColor(dpy, DefaultColormap(dpy, scr), &xc))
			col[i] = xc.pixel;
	}
	font = load("-*-helvetica-medium-r-normal--12-*", "6x13");
	bold = load("-*-helvetica-bold-r-normal--12-*", "7x13bold");
	big = load("-*-helvetica-bold-r-normal--18-*", "9x15bold");
	gc = XCreateGC(dpy, RootWindow(dpy, scr), 0, NULL);
	if (argc == 3 && !strcmp(argv[1], "-wait")) {
		font = load("-*-helvetica-medium-r-normal--14-*", "8x13");
		wait_screen(!strcmp(argv[2], "off"));
		return 0;
	}
	if (argc != 1) {
		fprintf(stderr, "usage: ttlogout [-wait off|reboot]\n");
		return 2;
	}
	here = local();

	for (bw = i = 0; i < B_N; i++)
		if ((w = text_w(bold, label[i])) > bw)
			bw = w;
	bw += 28;
	win_w = B_N * bw + (B_N - 1) * GAP + 2 * PAD;
	if (win_w < text_w(font, "Cannot find this session's window manager: use its own menu.") + 2 * PAD)
		win_w = text_w(font, "Cannot find this session's window manager: use its own menu.") + 2 * PAD;
	by = PAD + big->ascent + big->descent + 8 + font->ascent + font->descent + 18;
	win_h = by + BTN_H + PAD;
	for (i = 0; i < B_N; i++)
		bx[i] = win_w - PAD - (B_N - i) * bw - (B_N - 1 - i) * GAP;

	wa.override_redirect = True;
	wa.background_pixel = col[C_FACE];
	wa.event_mask = ExposureMask | ButtonPressMask | ButtonReleaseMask | KeyPressMask;
	win = XCreateWindow(dpy, RootWindow(dpy, scr), (DisplayWidth(dpy, scr) - win_w) / 2,
			    (DisplayHeight(dpy, scr) - win_h) / 2, win_w, win_h, 0,
			    CopyFromParent, InputOutput, CopyFromParent,
			    CWOverrideRedirect | CWBackPixel | CWEventMask, &wa);
	XStoreName(dpy, win, "ttlogout");
	XMapRaised(dpy, win);
	XWindowEvent(dpy, win, ExposureMask, &ev);
	draw();
	/* ours alone until answered. A menu that started us may still hold
	 * the pointer; another ttlogout holds it for good */
	for (i = 0; XGrabPointer(dpy, win, False, ButtonPressMask | ButtonReleaseMask, GrabModeAsync,
				 GrabModeAsync, None, None, CurrentTime) != GrabSuccess; i++) {
		if (i == 5)
			return 1;
		sleep(1);
	}
	XGrabKeyboard(dpy, win, False, GrabModeAsync, GrabModeAsync, CurrentTime);

	for (;;) {
		XNextEvent(dpy, &ev);
		switch (ev.type) {
		case Expose:
			if (ev.xexpose.count == 0)
				draw();
			break;
		case KeyPress:
			switch (XLookupKeysym(&ev.xkey, 0)) {
			case XK_Escape:
				return 0;
			case XK_Return:
			case XK_KP_Enter:
				if (finish(B_LOGOUT))
					return 0;
			}
			break;
		case ButtonPress:
			if (ev.xbutton.button == Button1 && (pressed = hit(ev.xbutton.x, ev.xbutton.y)) >= 0)
				button(pressed, 1);
			break;
		case ButtonRelease:
			if (ev.xbutton.button != Button1 || pressed < 0)
				break;
			i = pressed;
			pressed = -1;
			button(i, 0);
			if (hit(ev.xbutton.x, ev.xbutton.y) == i && finish(i))
				return 0;
			break;
		}
	}
}
