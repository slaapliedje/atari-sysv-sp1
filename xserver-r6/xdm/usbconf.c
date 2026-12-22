/*
 * usbconf - USB in a window: what is plugged in, the USB disks with
 * Mount and Unmount, and the joysticks live (every axis, hat and button
 * as it moves, so a controller's layout can be read off by trying it).
 *
 *   usbconf            the window, on $DISPLAY
 *   usbconf -l         the devices and disks as text
 *
 * It asks the ub driver (sp1 driver-ub) through /dev/ub0 and /dev/joyN.
 * The disks are the whole USB stick, /dev/dsk/usbN; Mount puts its first
 * FAT partition on /usbN with pcfs (the patcher's pcfs feature), read-only
 * or read-write.  Mounting needs root, as mount does; the rest does not.
 * Without `ubtool daemon` running no device is ever enumerated: the window
 * says so.
 *
 * Plain Xlib, drawn like ttpanel and atwconf.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include "ubioc.h"

/* not declared by ASV's headers in this mode */
extern int ioctl(int, int, ...);
extern int select(int, fd_set *, fd_set *, fd_set *, struct timeval *);
extern int gettimeofday(struct timeval *, void *);

#define UBCTL		"/dev/ub0"
#define MNTTAB		"/etc/mnttab"
#define REFRESH_MS	2000	/* the device and disk lists */
#define JOY_MS		40	/* the joystick page: how often it looks */

static struct ub_devinfo	dev[UB_NDEV];
static struct ub_storinfo	stor[UB_NSTOR];
static struct ub_joyinfo	joy[UB_NJOY];
static struct ub_joystate	js;
static int	state = -1;		/* ub_state | bus << 8; -1: no driver */
static int	ndev, njoy;
static char	mounted[UB_NSTOR][64];	/* the mount point, or "" */
static int	mounted_rw[UB_NSTOR];

static const char *class_name(int c)
{
	switch (c) {
	case 0:	   return "(per interface)";
	case 1:	   return "audio";
	case 2:	   return "communications";
	case 3:	   return "HID";
	case 7:	   return "printer";
	case 8:	   return "storage";
	case 9:	   return "hub";
	case 0xe0: return "wireless";
	case 0xff: return "vendor";
	}
	return "other";
}

static const char *usage_name(int u)
{
	static const char *n[] = { "axis", "X", "Y", "Z", "Rx", "Ry", "Rz", "slider",
				   "dial", "wheel", "rudder", "throttle", "accel", "brake", "hat" };

	return u > 0 && u < (int)(sizeof n / sizeof n[0]) ? n[u] : "axis";
}

/* --- what the driver knows ----------------------------------------------- */

static void read_mnttab(void)
{
	FILE *f = fopen(MNTTAB, "r");
	char line[256], spec[128], mp[128], fs[32], opt[128];
	int i;

	for (i = 0; i < UB_NSTOR; i++)
		mounted[i][0] = '\0', mounted_rw[i] = 0;
	if (f == NULL)
		return;
	while (fgets(line, sizeof line, f) != NULL) {
		opt[0] = '\0';
		if (sscanf(line, "%127s %127s %31s %127s", spec, mp, fs, opt) < 2)
			continue;
		if (strncmp(spec, "/dev/dsk/usb", 12) != 0)
			continue;
		i = atoi(spec + 12);
		if (i >= 0 && i < UB_NSTOR) {
			strncpy(mounted[i], mp, sizeof mounted[i] - 1);
			mounted_rw[i] = strstr(opt, "rw") != NULL;
		}
	}
	fclose(f);
}

static void refresh(void)
{
	int fd = open(UBCTL, O_RDONLY), i;

	ndev = njoy = 0;
	memset(dev, 0, sizeof dev);
	memset(stor, 0, sizeof stor);
	memset(joy, 0, sizeof joy);
	if (fd < 0) {
		state = -1;
		return;
	}
	state = ioctl(fd, UBIOC_STATUS, 0);
	if (ioctl(fd, UBIOC_DEVS, dev) < 0)
		memset(dev, 0, sizeof dev);
	if (ioctl(fd, UBIOC_STOR, stor) < 0)
		memset(stor, 0, sizeof stor);
	if (ioctl(fd, UBIOC_JOYINFO, joy) < 0)
		memset(joy, 0, sizeof joy);
	close(fd);
	for (i = 0; i < UB_NDEV; i++)
		ndev += dev[i].present != 0;
	for (i = 0; i < UB_NJOY; i++)
		njoy += joy[i].present != 0;
	read_mnttab();
}

static int read_joy(int n)
{
	char path[32];
	int fd, r;

	sprintf(path, "/dev/joy%d", n);
	memset(&js, 0, sizeof js);
	if ((fd = open(path, O_RDONLY)) < 0)
		return 0;
	r = ioctl(fd, UBIOC_JOY, &js);
	close(fd);
	return r >= 0 && js.present;
}

static int cur_joy;		/* the joystick on show (set by the page) */

/* the shown joystick's state differs from the last look */
static int joy_changed(void)
{
	static struct ub_joystate last;
	static int last_joy = -1;
	int changed;

	if (!read_joy(cur_joy))
		return last_joy != -2 ? (last_joy = -2, 1) : 0;
	changed = cur_joy != last_joy || memcmp(&js, &last, sizeof js) != 0;
	last = js;
	last_joy = cur_joy;
	return changed;
}

static const char *bus_name(void)
{
	switch (state >> 8) {
	case UB_BUS_LIGHTNING:	return "Lightning VME";
	case UB_BUS_NETUSBEE:	return "NetUSBee";
	}
	return "USB";
}

static const char *state_text(void)
{
	static char s[96];

	if (state < 0)
		return "No USB driver (/dev/ub0): the ub module is not loaded.";
	switch (state & 0xff) {
	case UB_NOCHIP:
		return "No USB card answers (a Lightning VME or a NetUSBee).";
	case UB_CHIP:
		sprintf(s, "%s found, but not started: is `ubtool daemon` running?", bus_name());
		return s;
	}
	sprintf(s, "%s, running: %d device%s.", bus_name(), ndev, ndev == 1 ? "" : "s");
	return s;
}

/* --- Mount and Unmount ------------------------------------------------- */

static char message[256];

static int run(const char *cmd)
{
	char c[400];
	int r;

	sprintf(c, "%s > /tmp/usbconf.$$ 2>&1; r=$?; [ $r != 0 ] && sed 1q /tmp/usbconf.$$; rm -f /tmp/usbconf.$$; exit $r", cmd);
	r = system(c);
	return r;
}

static void do_mount(int u, int rw)
{
	char cmd[200], mp[32];
	struct stat st;

	sprintf(mp, "/usb%d", u);
	if (stat(mp, &st) < 0 && mkdir(mp, 0755) < 0) {
		sprintf(message, "Cannot make %s: %s.", mp, strerror(errno));
		return;
	}
	sprintf(cmd, "/sbin/mount -F pcfs %s/dev/dsk/usb%d %s", rw ? "-o rw " : "", u, mp);
	if (run(cmd) != 0)
		sprintf(message, "The stick did not mount: it needs a FAT partition, and the pcfs feature.");
	else
		sprintf(message, "Mounted on %s%s.", mp, rw ? ", read-write: unmount before you pull it out" : ", read-only");
	read_mnttab();
}

static void do_umount(int u)
{
	char cmd[200];

	sprintf(cmd, "/sbin/umount %s", mounted[u]);
	if (run(cmd) != 0)
		sprintf(message, "%s is busy: close what uses it (a shell in it, say), then try again.", mounted[u]);
	else
		sprintf(message, "Unmounted: the stick can come out.");
	read_mnttab();
}

/* --- text mode ----------------------------------------------------------- */

static int list(void)
{
	int i;

	refresh();
	printf("%s\n", state_text());
	for (i = 0; i < UB_NDEV; i++)
		if (dev[i].present)
			printf("  %2d  %04x:%04x  %-14s %s %s\n", dev[i].addr, dev[i].vid & 0xffff,
			       dev[i].pid & 0xffff, class_name(dev[i].class),
			       strstr(dev[i].prod, "Root Hub") ? bus_name() : dev[i].mf,
			       strstr(dev[i].prod, "Root Hub") ? "root hub" : dev[i].prod);
	for (i = 0; i < UB_NSTOR; i++)
		if (stor[i].present)
			printf("disk /dev/dsk/usb%d: %s %s, %lu MB%s%s%s\n", i, stor[i].vendor, stor[i].product,
			       stor[i].blocks / 1024 * stor[i].blocksize / 1024,
			       stor[i].ready ? "" : ", not ready",
			       mounted[i][0] ? ", mounted on " : "", mounted[i]);
	for (i = 0; i < UB_NJOY; i++)
		if (joy[i].present)
			printf("joystick /dev/joy%d: %s, %d axes, %d hats, %d buttons\n", i, joy[i].prod,
			       joy[i].naxes, joy[i].nhats, joy[i].nbuttons);
	return 0;
}

/* --- drawing, as ttpanel ------------------------------------------------ */

enum { C_FACE, C_LIGHT, C_SHADOW, C_DARK, C_TEXT, C_BLUE, C_WHITE, C_GREY, C_LIT, C_N };
static const char *cname[C_N] = {
	"#a8b4c4", "#dde4ee", "#6c7888", "#3c4450", "#101418", "#3c5c8c",
	"#ffffff", "#5c6878", "#e8a020"
};
static unsigned long col[C_N];

static Display	*dpy;
static int	scr;
static Window	win;
static Pixmap	buf;			/* drawn here, then copied: no flicker */
static GC	gc;
static XFontStruct *font, *bold;

static void fg(int c) { XSetForeground(dpy, gc, col[c]); }
static void rect(int c, int x, int y, int w, int h) { fg(c); XFillRectangle(dpy, buf, gc, x, y, w, h); }
static void line(int c, int x0, int y0, int x1, int y1) { fg(c); XDrawLine(dpy, buf, gc, x0, y0, x1, y1); }

static void bevel(int x, int y, int w, int h, int sunk)
{
	int hi = sunk ? C_SHADOW : C_LIGHT, lo = sunk ? C_LIGHT : C_SHADOW;

	line(hi, x, y, x + w - 1, y);
	line(hi, x, y, x, y + h - 1);
	line(lo, x + 1, y + h - 1, x + w - 1, y + h - 1);
	line(lo, x + w - 1, y + 1, x + w - 1, y + h - 1);
}

static void text(XFontStruct *f, int c, int x, int y, const char *s)
{
	XSetFont(dpy, gc, f->fid);
	fg(c);
	XDrawString(dpy, buf, gc, x, y + f->ascent, s, (int)strlen(s));
}

static int text_w(XFontStruct *f, const char *s)
{
	return XTextWidth(f, s, (int)strlen(s));
}

static int open_x(void)
{
	XColor xc;
	Colormap cm;
	int i;

	if ((dpy = XOpenDisplay(NULL)) == NULL)
		return 0;
	scr = DefaultScreen(dpy);
	cm = DefaultColormap(dpy, scr);
	for (i = 0; i < C_N; i++) {
		col[i] = (i == C_WHITE || i == C_LIGHT || i == C_FACE) ? WhitePixel(dpy, scr) : BlackPixel(dpy, scr);
		if (XParseColor(dpy, cm, cname[i], &xc) && XAllocColor(dpy, cm, &xc))
			col[i] = xc.pixel;
	}
	if ((font = XLoadQueryFont(dpy, "-*-helvetica-medium-r-normal--12-*")) == NULL &&
	    (font = XLoadQueryFont(dpy, "6x13")) == NULL &&
	    (font = XLoadQueryFont(dpy, "fixed")) == NULL)
		return 0;
	if ((bold = XLoadQueryFont(dpy, "-*-helvetica-bold-r-normal--14-*")) == NULL &&
	    (bold = XLoadQueryFont(dpy, "7x13bold")) == NULL)
		bold = font;
	return 1;
}

static int io_error(Display *d)
{
	exit(0);
	return 0;
}

/* --- the window ------------------------------------------------------- */

#define W	580
#define H	440
#define PAD	12
#define BTN_H	24
#define TAB_Y	(PAD + 24)
#define BODY_Y	(TAB_Y + BTN_H + 8)
#define MSG_Y	(H - PAD - BTN_H - 22)
#define ROW_H	20

typedef struct {
	int	x, y, w;
	const char *label;
	int	on;
} Btn;

enum { P_DEVS, P_DISKS, P_JOY, P_N };
static const char *page_name[P_N] = { "Devices", "Disks", "Joysticks" };
static int	page = P_DEVS, cur_joy;
static Btn	tab[P_N], b_close, b_mro[UB_NSTOR], b_mrw[UB_NSTOR], b_umount[UB_NSTOR], b_joy[UB_NJOY];

static void draw_btn(const Btn *b, int sunk, int selected)
{
	int tw = text_w(font, b->label);

	rect(selected ? C_LIGHT : C_FACE, b->x, b->y, b->w, BTN_H);
	bevel(b->x, b->y, b->w, BTN_H, sunk || selected);
	text(selected ? bold : font, b->on ? C_TEXT : C_GREY,
	     b->x + (b->w - (selected ? text_w(bold, b->label) : tw)) / 2,
	     b->y + (BTN_H - font->ascent - font->descent) / 2, b->label);
}

static int in_btn(const Btn *b, int x, int y)
{
	return b->on && x >= b->x && x < b->x + b->w && y >= b->y && y < b->y + BTN_H;
}

static void layout(void)
{
	int i, x = PAD;

	for (i = 0; i < P_N; i++) {
		tab[i].x = x;
		tab[i].y = TAB_Y;
		tab[i].w = text_w(bold, page_name[i]) + 28;
		tab[i].label = page_name[i];
		tab[i].on = 1;
		x += tab[i].w + 4;
	}
	b_close.w = 80;
	b_close.x = W - PAD - b_close.w;
	b_close.y = H - PAD - BTN_H;
	b_close.label = "Close";
	b_close.on = 1;
}

static void draw_devs(void)
{
	int y = BODY_Y, i;
	char s[160];

	text(bold, C_TEXT, PAD, y, "Addr");
	text(bold, C_TEXT, PAD + 42, y, "ID");
	text(bold, C_TEXT, PAD + 132, y, "Kind");
	text(bold, C_TEXT, PAD + 254, y, "Maker, product");
	y += ROW_H;
	for (i = 0; i < UB_NDEV && y < MSG_Y - ROW_H; i++) {
		if (!dev[i].present)
			continue;
		sprintf(s, "%3d", dev[i].addr);
		text(font, C_TEXT, PAD, y, s);
		sprintf(s, "%04x:%04x", dev[i].vid & 0xffff, dev[i].pid & 0xffff);
		text(font, C_TEXT, PAD + 42, y, s);
		text(font, C_TEXT, PAD + 132, y, class_name(dev[i].class));
		if (strstr(dev[i].prod, "Root Hub"))	/* the driver's one name for both cards */
			sprintf(s, "%s root hub", bus_name());
		else
			sprintf(s, "%s%s%s", dev[i].mf, dev[i].mf[0] && dev[i].prod[0] ? ", " : "", dev[i].prod);
		text(font, C_TEXT, PAD + 254, y, s);
		y += ROW_H;
	}
	if (ndev == 0)
		text(font, C_GREY, PAD, y, "Nothing plugged in.");
}

static void draw_disks(void)
{
	int y = BODY_Y, i, any = 0, root = getuid() == 0;
	char s[200];

	for (i = 0; i < UB_NSTOR; i++) {
		b_mro[i].on = b_mrw[i].on = b_umount[i].on = 0;
		if (!stor[i].present)
			continue;
		any = 1;
		sprintf(s, "/dev/dsk/usb%d   %s %s", i, stor[i].vendor, stor[i].product);
		text(bold, C_TEXT, PAD, y, s);
		y += ROW_H;
		if (!stor[i].ready)
			strcpy(s, "Not ready (no medium, or still starting).");
		else if (mounted[i][0])
			sprintf(s, "%lu MB, mounted on %s, %s.", stor[i].blocks / 1024 * stor[i].blocksize / 1024,
				mounted[i], mounted_rw[i] ? "read-write" : "read-only");
		else
			sprintf(s, "%lu MB, not mounted.", stor[i].blocks / 1024 * stor[i].blocksize / 1024);
		text(font, C_TEXT, PAD + 16, y, s);
		y += ROW_H + 2;
		b_mro[i].x = PAD + 16;
		b_mro[i].w = text_w(font, "Mount read-only") + 24;
		b_mrw[i].x = b_mro[i].x + b_mro[i].w + 8;
		b_mrw[i].w = text_w(font, "Mount read-write") + 24;
		b_umount[i].x = b_mrw[i].x + b_mrw[i].w + 8;
		b_umount[i].w = text_w(font, "Unmount") + 24;
		b_mro[i].y = b_mrw[i].y = b_umount[i].y = y;
		b_mro[i].label = "Mount read-only";
		b_mrw[i].label = "Mount read-write";
		b_umount[i].label = "Unmount";
		b_mro[i].on = b_mrw[i].on = root && stor[i].ready && !mounted[i][0];
		b_umount[i].on = root && mounted[i][0];
		draw_btn(&b_mro[i], 0, 0);
		draw_btn(&b_mrw[i], 0, 0);
		draw_btn(&b_umount[i], 0, 0);
		y += BTN_H + 14;
	}
	if (!any)
		text(font, C_GREY, PAD, y, "No USB disk.");
	else if (!root)
		text(font, C_GREY, PAD, y, "Only root can mount and unmount.");
}

/* a hat: eight directions round a centre, the one held lit */
static void draw_hat(int x, int y, int v)
{
	static const int dx[8] = { 0, 1, 1, 1, 0, -1, -1, -1 }, dy[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };
	int d;

	rect(C_WHITE, x, y, 42, 42);
	bevel(x, y, 42, 42, 1);
	for (d = 0; d < 8; d++)
		rect(d == v ? C_LIT : C_LIGHT, x + 17 + dx[d] * 13, y + 17 + dy[d] * 13, 8, 8);
	rect(v < 0 ? C_BLUE : C_LIGHT, x + 17, y + 17, 8, 8);
}

static void draw_joy(void)
{
	int y = BODY_Y, i, n = 0, bx, by;
	char s[120];
	const struct ub_joyinfo *j;

	for (i = 0; i < UB_NJOY; i++) {
		b_joy[i].on = 0;
		if (!joy[i].present)
			continue;
		b_joy[i].label = joy[i].prod[0] ? joy[i].prod : "joystick";
		b_joy[i].w = text_w(font, b_joy[i].label) + 20;
		b_joy[i].x = PAD + n;
		b_joy[i].y = y;
		b_joy[i].on = 1;
		draw_btn(&b_joy[i], 0, i == cur_joy);
		n += b_joy[i].w + 6;
	}
	if (n == 0) {
		text(font, C_GREY, PAD, y, "No joystick.");
		return;
	}
	if (!joy[cur_joy].present)
		for (cur_joy = 0; cur_joy < UB_NJOY && !joy[cur_joy].present; cur_joy++)
			;
	j = &joy[cur_joy];
	y += BTN_H + 8;
	if (!read_joy(cur_joy)) {
		sprintf(s, "/dev/joy%d does not answer.", cur_joy);
		text(font, C_GREY, PAD, y, s);
		return;
	}
	/* the axes: a bar each, centre marked, the value as a number */
	for (i = 0; i < js.naxes && i < UB_JOY_AXES; i++) {
		int ay = y + (i % 8) * 18, ax = PAD + (i / 8) * 280, w = 160, v = js.axis[i];
		int p = (int)(((long)v + 32768) * (w - 4) / 65535);

		text(font, C_TEXT, ax, ay, usage_name(j->axis_usage[i]));
		rect(C_WHITE, ax + 52, ay + 2, w, 12);
		bevel(ax + 52, ay + 2, w, 12, 1);
		line(C_GREY, ax + 52 + w / 2, ay + 3, ax + 52 + w / 2, ay + 12);
		rect(C_BLUE, ax + 53 + p, ay + 3, 3, 10);
		sprintf(s, "%6d", v);
		text(font, C_TEXT, ax + 52 + w + 6, ay, s);
	}
	y += (js.naxes > 8 ? 8 : js.naxes) * 18 + 10;
	/* the hats */
	for (i = 0; i < js.nhats && i < UB_JOY_HATS; i++) {
		sprintf(s, "hat %d", i);
		text(font, C_TEXT, PAD + i * 60, y, s);
		draw_hat(PAD + i * 60, y + 16, js.hat[i]);
	}
	if (js.nhats)
		y += 66;
	/* the buttons: numbered boxes, lit while held */
	for (i = 0; i < js.nbuttons && i < UB_JOY_BUTTONS; i++) {
		int on = (js.buttons[i >> 5] >> (i & 31)) & 1;

		bx = PAD + (i % 16) * 34;
		by = y + (i / 16) * 26;
		if (by > MSG_Y - 24)
			break;
		rect(on ? C_LIT : C_WHITE, bx, by, 30, 22);
		bevel(bx, by, 30, 22, 1);
		sprintf(s, "%d", i + 1);
		text(font, C_TEXT, bx + (30 - text_w(font, s)) / 2, by + 4, s);
	}
}

static void draw(void)
{
	int i;

	rect(C_FACE, 0, 0, W, H);
	text(bold, C_TEXT, PAD, PAD, "USB");
	text(font, C_TEXT, PAD + 46, PAD + 2, state_text());
	for (i = 0; i < P_N; i++)
		draw_btn(&tab[i], 0, i == page);
	line(C_SHADOW, PAD, BODY_Y - 4, W - PAD, BODY_Y - 4);
	switch (page) {
	case P_DEVS:  draw_devs(); break;
	case P_DISKS: draw_disks(); break;
	case P_JOY:   draw_joy(); break;
	}
	if (message[0])
		text(font, C_TEXT, PAD, MSG_Y, message);
	draw_btn(&b_close, 0, 0);
	XCopyArea(dpy, buf, win, gc, 0, 0, W, H, 0, 0);
}

static void make_window(void)
{
	XSetWindowAttributes wa;
	XSizeHints sh;
	Window r = RootWindow(dpy, scr);

	wa.background_pixel = col[C_FACE];
	wa.event_mask = ExposureMask | ButtonPressMask | ButtonReleaseMask | KeyPressMask | StructureNotifyMask;
	win = XCreateWindow(dpy, r, (DisplayWidth(dpy, scr) - W) / 2, (DisplayHeight(dpy, scr) - H) / 2,
			    W, H, 0, CopyFromParent, InputOutput, CopyFromParent, CWBackPixel | CWEventMask, &wa);
	sh.flags = PPosition | PSize | PMinSize | PMaxSize;
	sh.x = (DisplayWidth(dpy, scr) - W) / 2;
	sh.y = (DisplayHeight(dpy, scr) - H) / 2;
	sh.width = sh.min_width = sh.max_width = W;
	sh.height = sh.min_height = sh.max_height = H;
	XSetWMNormalHints(dpy, win, &sh);
	XStoreName(dpy, win, "USB");
	gc = XCreateGC(dpy, win, 0, NULL);
	buf = XCreatePixmap(dpy, win, W, H, DefaultDepth(dpy, scr));
	XMapRaised(dpy, win);
}

static long now_ms(void)
{
	struct timeval tv;

	gettimeofday(&tv, NULL);
	return tv.tv_sec * 1000L + tv.tv_usec / 1000;
}

static int window(void)
{
	XEvent ev;
	Btn *down = NULL;
	int i, xfd, u = -1, act = 0;
	long last = 0;

	if (!open_x()) {
		fprintf(stderr, "usbconf: cannot open the display (usbconf -l works without X)\n");
		return 1;
	}
	XSetIOErrorHandler(io_error);
	layout();
	refresh();
	make_window();
	xfd = ConnectionNumber(dpy);
	for (;;) {
		long t;

		while (XPending(dpy)) {
			XNextEvent(dpy, &ev);
			switch (ev.type) {
			case Expose:
				if (ev.xexpose.count == 0)
					XCopyArea(dpy, buf, win, gc, 0, 0, W, H, 0, 0);
				break;
			case MapNotify:
				draw();
				break;
			case ButtonPress:
				down = NULL;
				for (i = 0; i < P_N; i++)
					if (in_btn(&tab[i], ev.xbutton.x, ev.xbutton.y)) {
						page = i;
						message[0] = '\0';
						draw();
					}
				if (in_btn(&b_close, ev.xbutton.x, ev.xbutton.y))
					down = &b_close;
				for (i = 0; i < UB_NSTOR && page == P_DISKS; i++) {
					if (in_btn(&b_mro[i], ev.xbutton.x, ev.xbutton.y))
						down = &b_mro[i], u = i, act = 1;
					else if (in_btn(&b_mrw[i], ev.xbutton.x, ev.xbutton.y))
						down = &b_mrw[i], u = i, act = 2;
					else if (in_btn(&b_umount[i], ev.xbutton.x, ev.xbutton.y))
						down = &b_umount[i], u = i, act = 3;
				}
				for (i = 0; i < UB_NJOY && page == P_JOY; i++)
					if (in_btn(&b_joy[i], ev.xbutton.x, ev.xbutton.y)) {
						cur_joy = i;
						draw();
					}
				if (down) {
					draw_btn(down, 1, 0);
					XCopyArea(dpy, buf, win, gc, 0, 0, W, H, 0, 0);
				}
				break;
			case ButtonRelease:
				if (down == NULL)
					break;
				if (in_btn(down, ev.xbutton.x, ev.xbutton.y)) {
					if (down == &b_close)
						return 0;
					strcpy(message, act == 3 ? "Unmounting ..." : "Mounting ...");
					draw();
					XFlush(dpy);
					if (act == 3)
						do_umount(u);
					else
						do_mount(u, act == 2);
				}
				down = NULL;
				draw();
				break;
			case KeyPress: {
				KeySym k = XLookupKeysym(&ev.xkey, 0);

				if (k == XK_Escape || k == XK_q)
					return 0;
				if (k == XK_Tab) {
					page = (page + 1) % P_N;
					message[0] = '\0';
					draw();
				}
				break;
			}
			}
		}
		t = now_ms();
		if (t - last >= REFRESH_MS) {
			refresh();
			last = t;
			draw();
		} else if (page == P_JOY && joy_changed()) {
			/* the joystick, live: drawn only when it moved, and the
			 * server waited for, so the picture never lags behind
			 * a queue of older ones (a TT draws the window more
			 * slowly than a stick changes) */
			draw();
			XSync(dpy, False);
		}
		XFlush(dpy);
		{
			fd_set r;
			struct timeval tv;

			FD_ZERO(&r);
			FD_SET(xfd, &r);
			tv.tv_sec = 0;
			tv.tv_usec = (page == P_JOY ? JOY_MS : 250) * 1000L;
			select(xfd + 1, &r, NULL, NULL, &tv);
		}
	}
}

int main(int argc, char **argv)
{
	if (argc > 1 && !strcmp(argv[1], "-l"))
		return list();
	if (argc > 1) {
		fprintf(stderr, "usage: usbconf [-l]\n");
		return 2;
	}
	return window();
}
