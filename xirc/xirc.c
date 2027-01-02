/*
 * xirc - a Motif window for ircII
 *
 * ircII does the talking: the connection (TLS through Manx's stack on
 * Atari System V), PINGs, CTCP answers, its records. xirc starts it as
 *
 *	irc -d -b -l SCRIPT [-e irc off] NICK SERVER:PORT
 *
 * on two pipes. SCRIPT (xirc.irc, built in as script.h) has ircII echo
 * every line from the server tagged "@XIRC@ ", and turns ircII's own
 * display of messages, joins, names and topics off; xirc reads the tagged
 * lines as IRC and keeps a buffer per channel and per private chat, with
 * the channel's nicks and topic. ircII's other output (whois, errors,
 * /help) comes untagged and is shown in the buffer on screen. What is
 * typed goes to ircII: text as /quote PRIVMSG to the buffer's channel or
 * nick, the commands that need a channel with the one on screen, the rest
 * as typed.
 *
 * The conversation is drawn by xirc itself in a drawing area (Motif's
 * text widget has one colour): lines are kept with their mIRC colour and
 * attribute codes and laid out again when the width changes. The look
 * (stars, brackets, the status bar, the short commands) follows BitchX;
 * none of its code or art is used.
 *
 * Motif 1.1 calls only: on Atari System V it is linked against the
 * system's own libXm.so (OSF/Motif 1.1.1), and builds the same with
 * Motif 2 elsewhere.
 *
 * Part of the Atari System V service pack (sp1): GPL version 2, see
 * ../LICENSE.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/time.h>

#include <X11/Intrinsic.h>
#include <X11/StringDefs.h>
#include <X11/Shell.h>
#include <X11/Xatom.h>
#include <Xm/Xm.h>
#include <Xm/MainW.h>
#include <Xm/Form.h>
#include <Xm/DrawingA.h>
#include <Xm/ScrollBar.h>
#include <Xm/TextF.h>
#include <Xm/List.h>
#include <Xm/Label.h>
#include <Xm/PushB.h>
#include <Xm/CascadeB.h>
#include <Xm/RowColumn.h>
#include <Xm/SelectioB.h>
#include <Xm/MessageB.h>
#include <Xm/ToggleB.h>
#include <Xm/Separator.h>
#include <Xm/Protocols.h>

#include "script.h"

#define TAG		"@XIRC@ "
#define VERSION		"2.0"
#define MAXBUF		64		/* buffers: status, channels, chats */
#define MAXLINES	1200		/* lines kept in a buffer */
#define MAXROWS		40		/* screen rows one line may wrap into */
#define MAXNICK		400		/* nicks shown for a channel */
#define NICKLEN		32
#define HOSTLEN		72
#define CHUNK		400		/* longest text in one PRIVMSG */
#define HIST		40		/* lines typed, for Up and Down */
#define NARG		24		/* Args for one widget, at most */
#define NURL		20		/* addresses remembered for /url */
#define NMSGTAB		8		/* nicks Tab offers for /msg */

/* what a line's text may hold, as IRC has it: ^C fg[,bg], ^B bold,
 * ^O all off, ^V reverse, ^_ underline.  The colours are mIRC's 16. */
#define K_COL	'\003'
#define K_BOLD	'\002'
#define K_OFF	'\017'
#define K_REV	'\026'
#define K_UL	'\037'
/* the ones xirc's own lines are made of */
#define C_WHITE	"\00300"
#define C_BLUE	"\00312"
#define C_GREEN	"\00309"
#define C_RED	"\00304"
#define C_PURP	"\00306"
#define C_ORAN	"\00307"
#define C_YELL	"\00308"
#define C_TEAL	"\00310"
#define C_CYAN	"\00311"
#define C_PINK	"\00313"
#define C_GREY	"\00314"
#define C_OFF	"\017"
#define BOLD	"\002"
#define STARS	C_BLUE "*" C_TEAL "*" C_CYAN "*" C_OFF " "

enum { B_STATUS, B_CHANNEL, B_CHAT };

typedef struct {
	char	pfx;			/* '@', '+' or ' ' */
	char	nick[NICKLEN];
	char	host[HOSTLEN];		/* user@host, once seen */
} Nick;

typedef struct {
	int	type;
	char	name[64];
	char	**ln;			/* the lines, oldest first */
	short	*rw;			/* screen rows each takes at the view's width */
	int	nln;
	long	rows;			/* all of them */
	long	toprow;			/* the first row on screen */
	int	follow;			/* the view stays at the end */
	char	topic[400];
	char	modes[24];		/* the channel's, as 324 and MODE give them */
	Nick	*nicks;
	int	nnick;
	int	names_open;		/* a 353 list is being read */
	int	joined;
	int	unread, mention;
} Buf;

static XtAppContext app;
static Widget top, viewda, viewsb, statda, inputw, topicw, buflist, nicklist, targetw;
static Widget connect_dlg, join_dlg;
static Widget dlg_nick, dlg_server, dlg_port, dlg_name, dlg_tls, dlg_chans;

static Buf	*bufs[MAXBUF];
static int	nbuf, cur;		/* cur: the buffer on screen */
static char	me[NICKLEN];		/* our nick, from 001 and NICK */
static char	umode[24];		/* our modes */
static int	lag = -1;		/* seconds the server took to answer, -1 unknown */
static long	lag_sent;		/* when the PING not yet answered went out */
static int	away, away_msgs;
static char	urls[NURL][200];
static int	nurl;
static char	msgtab[NMSGTAB][NICKLEN];	/* who wrote to us, newest first */
static int	nmsgtab, msgtab_at;

static pid_t	child = -1;
static int	to_irc = -1, from_irc = -1;
static XtInputId in_id;
static char	inbuf[8192];
static int	inlen;
static char	script_path[256];
static char	ircprog[256] = "irc";

static char	cf_nick[NICKLEN], cf_server[128] = "irc.libera.chat";
static char	cf_name[128], cf_chans[256];
static int	cf_port = 6697, cf_tls = 1, cf_rejoin = 1;

static char	*hist[HIST];
static int	nhist, hpos;

static void	show(int b);
static void	disconnect_irc(void);
static void	view_changed(void);
static void	view_resized(void);
static void	stat_draw(void);
static void	sel_dropped(int bi, int n);

/* --- small things ------------------------------------------------------ */

static char *
copystr(const char *s)
{
	char *p = malloc(strlen(s) + 1);

	if (p)
		strcpy(p, s);
	return p;
}

static int
eqcase(const char *a, const char *b)
{
	while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b))
		a++, b++;
	return *a == *b || tolower((unsigned char)*a) == tolower((unsigned char)*b);
}

static int
ischan(const char *s)
{
	return *s == '#' || *s == '&' || *s == '+' || *s == '!';
}

/* the first n bytes of a and b the same, case aside */
static int
ncase(const char *a, const char *b, int n)
{
	for (; n > 0; n--, a++, b++)
		if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
			return 0;
	return 1;
}

/* copy at most n-1 bytes of s into d */
static void
put(char *d, const char *s, int n)
{
	strncpy(d, s, n - 1);
	d[n - 1] = '\0';
}

/* IRC's colours, bold, underline and reverse out of s, in place */
static void
plain(char *s)
{
	char *d = s;

	while (*s) {
		unsigned char c = *s;

		if (c == 3) {			/* ^C, then fg[,bg] */
			s++;
			if (isdigit((unsigned char)*s)) s++;
			if (isdigit((unsigned char)*s)) s++;
			if (*s == ',' && isdigit((unsigned char)s[1])) {
				s += 2;
				if (isdigit((unsigned char)*s)) s++;
			}
			continue;
		}
		if (c == 2 || c == 15 || c == 22 || c == 29 || c == 31 || c == 30 || c == 17) {
			s++;
			continue;
		}
		if (c < 32 && c != '\t') {
			s++;
			continue;
		}
		*d++ = *s++;
	}
	*d = '\0';
}

/* --- the view: coloured text on black ----------------------------------- */

typedef struct {
	int	fg, bg;			/* 0-15, or -1: the view's own */
	int	bold, ul, rev;
} Attr;

static Display	*dpy;
static GC	vgc;
static XFontStruct *vfont, *vbold;
static int	cw, lh, asc;		/* a character's width, a row's height, the baseline */
static unsigned long pal[16];
static int	vcols = 72, vrows = 24;	/* the view, in characters */
static int	view_pending;
static int	sel_on, sel_buf = -1;	/* a selection: from (line, column) ... */
static int	sel_l0, sel_c0, sel_l1, sel_c1;	/* ... to (line, column), in order */
static int	anc_l, anc_c;		/* where the drag began */
static char	*sel_text;

static const char *palname[16] = {
	"#ffffff", "#000000", "#3a3aca", "#00a800", "#ff4040", "#a03030", "#b040c0", "#ff9000",
	"#ffff40", "#40ff40", "#00a8a8", "#40ffff", "#6a6aff", "#ff60ff", "#808080", "#c8c8c8"
};
#define DEF_FG	15
#define DEF_BG	1
#define STAT_BG	2

static void
attr_off(Attr *a)
{
	a->fg = a->bg = -1;
	a->bold = a->ul = a->rev = 0;
}

/* a control code at s: the bytes it takes (0: s is text), a changed by it */
static int
code(const char *s, Attr *a)
{
	const char *p = s;
	int v;

	switch (*s) {
	case K_BOLD: a->bold = !a->bold; return 1;
	case K_UL: a->ul = !a->ul; return 1;
	case K_REV: a->rev = !a->rev; return 1;
	case K_OFF: attr_off(a); return 1;
	case K_COL:
		p++;
		if (!isdigit((unsigned char)*p)) {
			a->fg = a->bg = -1;
			return 1;
		}
		v = *p++ - '0';
		if (isdigit((unsigned char)*p))
			v = v * 10 + *p++ - '0';
		a->fg = v & 15;
		if (*p == ',' && isdigit((unsigned char)p[1])) {
			p++;
			v = *p++ - '0';
			if (isdigit((unsigned char)*p))
				v = v * 10 + *p++ - '0';
			a->bg = v & 15;
		}
		return p - s;
	}
	if ((unsigned char)*s < 32)
		return 1;		/* anything else below a space: not shown */
	return 0;
}

/* where the rows of line s begin, counted in characters shown: brk[0] is
 * 0, brk[rows] the line's length. Broken at a space where there is one in
 * the row's second half. Returns the rows. */
static int
layout(const char *s, int cols, int *brk)
{
	Attr a;
	int i = 0, rows = 0, start = 0, space = -1, k;

	if (cols < 8)
		cols = 8;
	brk[0] = 0;
	while (*s) {
		if ((k = code(s, &a)) > 0) {
			s += k;
			continue;
		}
		if (i - start == cols && rows < MAXROWS - 1) {
			start = space > start + cols / 2 ? space : i;
			brk[++rows] = start;
			space = -1;
		}
		if (*s == ' ')
			space = i + 1;
		i++;
		s++;
	}
	brk[++rows] = i;
	return rows;
}

/* characters v0 to v1 of line s as one row at y; the ones from s0 to s1
 * are selected. dfg and dbg: the colours where the line names none. */
static void
draw_row(Window w, const char *s, int v0, int v1, int y, int s0, int s1, int dfg, int dbg, int width)
{
	Attr a;
	char run[256];
	int i = 0, k, n = 0, x = 2, fg = dfg, bg = dbg, bold = 0, ul = 0;

	attr_off(&a);
	for (;; s++) {
		int f, b, bo, u, in = *s && i >= v0 && i < v1;

		if (*s && (k = code(s, &a)) > 0) {
			s += k - 1;
			continue;
		}
		f = a.fg < 0 ? dfg : a.fg;
		b = a.bg < 0 ? dbg : a.bg;
		if (a.rev) { int t = f; f = b; b = t; }
		if (in && i >= s0 && i < s1) { int t = f; f = b; b = t; }
		bo = a.bold; u = a.ul;
		if (n > 0 && (!in || f != fg || b != bg || bo != bold || u != ul || n == (int)sizeof run)) {
			XSetForeground(dpy, vgc, pal[fg]);
			XSetBackground(dpy, vgc, pal[bg]);
			XSetFont(dpy, vgc, (bold && vbold ? vbold : vfont)->fid);
			XDrawImageString(dpy, w, vgc, x, y + asc, run, n);
			if (bold && !vbold)
				XDrawString(dpy, w, vgc, x + 1, y + asc, run, n);
			if (ul)
				XDrawLine(dpy, w, vgc, x, y + lh - 1, x + n * cw - 1, y + lh - 1);
			x += n * cw;
			n = 0;
		}
		if (!*s || i >= v1)
			break;
		if (in) {
			fg = f; bg = b; bold = bo; ul = u;
			run[n++] = *s;
		}
		i++;
	}
	XSetForeground(dpy, vgc, pal[dbg]);
	if (x < width)
		XFillRectangle(dpy, w, vgc, x, y, width - x, lh);
	XFillRectangle(dpy, w, vgc, 0, y, 2, lh);
}

/* the buffer's rows counted again, after the view's width changed */
static void
count_rows(Buf *b)
{
	int brk[MAXROWS + 1], i;

	b->rows = 0;
	for (i = 0; i < b->nln; i++)
		b->rows += b->rw[i] = layout(b->ln[i], vcols, brk);
}

static void
set_scrollbar(void)
{
	Buf *b = bufs[cur];
	long max = b->rows > vrows ? b->rows : vrows;
	Arg a[6];
	int n = 0;

	if (b->follow || b->toprow > max - vrows)
		b->toprow = max - vrows;
	if (b->toprow < 0)
		b->toprow = 0;
	/* (all four at once: each alone could be out of the old range) */
	XtSetArg(a[n], XmNmaximum, (int)max); n++;
	XtSetArg(a[n], XmNsliderSize, vrows); n++;
	XtSetArg(a[n], XmNvalue, (int)b->toprow); n++;
	XtSetArg(a[n], XmNpageIncrement, vrows > 1 ? vrows - 1 : 1); n++;
	XtSetValues(viewsb, a, n);
}

/* is character c of line l in the selection: the part of the row v0..v1
 * that is, as s0..s1 */
static void
sel_span(int l, int v0, int v1, int *s0, int *s1)
{
	*s0 = *s1 = 0;
	if (!sel_on || sel_buf != cur || l < sel_l0 || l > sel_l1)
		return;
	*s0 = l == sel_l0 ? sel_c0 : 0;
	*s1 = l == sel_l1 ? sel_c1 : 1 << 20;
	if (*s0 < v0) *s0 = v0;
	if (*s1 > v1) *s1 = v1;
	if (*s1 < *s0) *s1 = *s0;
}

static void
view_draw(void)
{
	Buf *b = bufs[cur];
	Window w = XtWindow(viewda);
	Dimension width;
	int brk[MAXROWS + 1], l, r, y = 0, rows, s0, s1;
	long row = 0;

	view_pending = 0;
	if (!w)
		return;
	XtVaGetValues(viewda, XmNwidth, &width, NULL);
	set_scrollbar();
	for (l = 0; l < b->nln && row + b->rw[l] <= b->toprow; l++)
		row += b->rw[l];
	for (; l < b->nln && y < vrows * lh; l++) {
		rows = layout(b->ln[l], vcols, brk);
		for (r = 0; r < rows && y < vrows * lh; r++, row++) {
			if (row < b->toprow)
				continue;
			sel_span(l, brk[r], brk[r + 1], &s0, &s1);
			draw_row(w, b->ln[l], brk[r], brk[r + 1], y, s0, s1, DEF_FG, DEF_BG, width);
			y += lh;
		}
	}
	XSetForeground(dpy, vgc, pal[DEF_BG]);
	XFillRectangle(dpy, w, vgc, 0, y, width, 4096);
}

static void
view_timer(XtPointer cd, XtIntervalId *id)
{
	if (view_pending)
		view_draw();
}

/* the buffer on screen has changed: drawn once for a burst of lines */
static void
view_changed(void)
{
	if (view_pending)
		return;
	view_pending = 1;
	XtAppAddTimeOut(app, 40, view_timer, NULL);
}

static void
view_resized(void)
{
	Dimension width, height;
	int c, i;

	XtVaGetValues(viewda, XmNwidth, &width, XmNheight, &height, NULL);
	c = ((int)width - 4) / cw;
	vrows = (int)height / lh;
	if (vrows < 1)
		vrows = 1;
	if (c < 8)
		c = 8;
	if (c != vcols) {
		vcols = c;
		for (i = 0; i < nbuf; i++)
			count_rows(bufs[i]);
	}
	view_changed();
}

static void
view_expose(Widget w, XtPointer cd, XtPointer d)
{
	XmDrawingAreaCallbackStruct *c = (XmDrawingAreaCallbackStruct *)d;

	if (c && c->event && c->event->type == Expose && c->event->xexpose.count > 0)
		return;
	view_changed();
}

static void
view_resize_cb(Widget w, XtPointer cd, XtPointer d)
{
	view_resized();
}

static void
view_scrolled(Widget w, XtPointer cd, XtPointer d)
{
	XmScrollBarCallbackStruct *s = (XmScrollBarCallbackStruct *)d;
	Buf *b = bufs[cur];

	b->toprow = s->value;
	b->follow = b->toprow >= b->rows - vrows;
	view_changed();
}

/* PgUp, PgDn and the wheel: by rows */
static void
view_scroll(int by)
{
	Buf *b = bufs[cur];

	b->toprow += by;
	if (b->toprow < 0)
		b->toprow = 0;
	b->follow = b->toprow >= b->rows - vrows;
	view_changed();
}

/* --- selecting text in the view ----------------------------------------- */

/* the line and the character at (x, y) */
static void
view_at(int x, int y, int *line, int *col)
{
	Buf *b = bufs[cur];
	int brk[MAXROWS + 1], l, rows, r;
	long want = b->toprow + (y < 0 ? 0 : y) / lh, row = 0;

	*line = b->nln > 0 ? b->nln - 1 : 0;
	*col = 1 << 20;
	for (l = 0; l < b->nln; l++) {
		if (want < row + b->rw[l]) {
			rows = layout(b->ln[l], vcols, brk);
			r = (int)(want - row);
			if (r >= rows)
				r = rows - 1;
			*line = l;
			*col = brk[r] + (x < 2 ? 0 : (x - 2 + cw / 2) / cw);
			if (*col > brk[r + 1])
				*col = brk[r + 1];
			return;
		}
		row += b->rw[l];
	}
}

/* the selected text, without the colours */
static char *
sel_string(void)
{
	Buf *b;
	char *out, *d;
	int l, n = 1;

	if (!sel_on || sel_buf < 0 || sel_buf >= nbuf)
		return NULL;
	b = bufs[sel_buf];
	for (l = sel_l0; l <= sel_l1 && l < b->nln; l++)
		n += strlen(b->ln[l]) + 1;
	if ((out = d = malloc(n)) == NULL)
		return NULL;
	for (l = sel_l0; l <= sel_l1 && l < b->nln; l++) {
		const char *s = b->ln[l];
		Attr a;
		int i = 0, k, c0 = l == sel_l0 ? sel_c0 : 0, c1 = l == sel_l1 ? sel_c1 : 1 << 20;

		for (; *s; s++) {
			if ((k = code(s, &a)) > 0) {
				s += k - 1;
				continue;
			}
			if (i >= c0 && i < c1)
				*d++ = *s;
			i++;
		}
		if (l < sel_l1)
			*d++ = '\n';
	}
	*d = '\0';
	return out;
}

static Boolean
sel_convert(Widget w, Atom *sel, Atom *target, Atom *type, XtPointer *val,
    unsigned long *len, int *fmt)
{
	if (*target != XA_STRING || sel_text == NULL)
		return False;
	*type = XA_STRING;
	*val = XtNewString(sel_text);
	*len = strlen(sel_text);
	*fmt = 8;
	return True;
}

static void
sel_lose(Widget w, Atom *sel)
{
	sel_on = 0;
	view_changed();
}

/* lines went from the front of buffer bi */
static void
sel_dropped(int bi, int n)
{
	if (!sel_on || sel_buf != bi)
		return;
	sel_l0 -= n; sel_l1 -= n; anc_l -= n;
	if (sel_l0 < 0 || anc_l < 0)
		sel_on = 0;
}

static void
sel_extend(int x, int y)
{
	int l, c;

	view_at(x, y, &l, &c);
	if (l < anc_l || (l == anc_l && c < anc_c)) {
		sel_l0 = l; sel_c0 = c; sel_l1 = anc_l; sel_c1 = anc_c;
	} else {
		sel_l0 = anc_l; sel_c0 = anc_c; sel_l1 = l; sel_c1 = c;
	}
	sel_on = sel_l0 != sel_l1 || sel_c0 != sel_c1;
	view_changed();
}

/* button 1 down: a selection begins; up: it is the X selection; 4 and 5
 * are the wheel */
static void
view_input(Widget w, XtPointer cd, XtPointer d)
{
	XmDrawingAreaCallbackStruct *c = (XmDrawingAreaCallbackStruct *)d;
	XEvent *e = c->event;

	if (e == NULL)
		return;
	if (e->type == ButtonPress && e->xbutton.button == Button1) {
		view_at(e->xbutton.x, e->xbutton.y, &anc_l, &anc_c);
		sel_buf = cur;
		sel_on = 0;
		view_changed();
	} else if (e->type == ButtonRelease && e->xbutton.button == Button1) {
		if (sel_buf == cur)
			sel_extend(e->xbutton.x, e->xbutton.y);
		if (sel_on) {
			free(sel_text);
			sel_text = sel_string();
			XtOwnSelection(viewda, XA_PRIMARY, e->xbutton.time, sel_convert, sel_lose, NULL);
		}
		XmProcessTraversal(inputw, XmTRAVERSE_CURRENT);
	} else if (e->type == ButtonPress && e->xbutton.button == 4)
		view_scroll(-3);
	else if (e->type == ButtonPress && e->xbutton.button == 5)
		view_scroll(3);
}

static void
view_motion(Widget w, XtPointer cd, XEvent *e, Boolean *go)
{
	if (e->type == MotionNotify && sel_buf == cur)
		sel_extend(e->xmotion.x, e->xmotion.y);
}

/* the fonts and the colours; the window need not be there yet */
static void
view_init(void)
{
	static const char *plain_f[] = { "7x13", "fixed", NULL };
	Colormap cm = DefaultColormapOfScreen(XtScreen(top));
	XColor c;
	int i;

	dpy = XtDisplay(top);
	vgc = XCreateGC(dpy, RootWindowOfScreen(XtScreen(top)), 0, NULL);
	for (i = 0; plain_f[i] && !vfont; i++)
		vfont = XLoadQueryFont(dpy, plain_f[i]);
	if (!vfont) {
		fprintf(stderr, "xirc: no fixed font\n");
		exit(1);
	}
	if (vfont->max_bounds.width == 7 && vfont->ascent + vfont->descent == 13)
		vbold = XLoadQueryFont(dpy, "7x13bold");
	if (vbold && (vbold->max_bounds.width != vfont->max_bounds.width))
		vbold = NULL;
	cw = vfont->max_bounds.width;
	asc = vfont->ascent;
	lh = vfont->ascent + vfont->descent;
	for (i = 0; i < 16; i++)
		/* (a colour the map has no room for: white, or black for the dark ones) */
		/* (XParseColor: an X11R4 server does not take "#rrggbb" as a name) */
		if (XParseColor(dpy, cm, palname[i], &c) && XAllocColor(dpy, cm, &c))
			pal[i] = c.pixel;
		else
			pal[i] = i == 1 || i == 2 ? BlackPixelOfScreen(XtScreen(top)) :
			    WhitePixelOfScreen(XtScreen(top));
}

/* --- buffers ----------------------------------------------------------- */

static XmString
listname(Buf *b)
{
	char s[80];

	sprintf(s, "%c %.60s", b->mention ? '!' : b->unread ? '*' : ' ', b->name);
	return XmStringCreateSimple(s);
}

static void
relabel(int i)
{
	XmString x = listname(bufs[i]);

	XmListReplaceItemsPos(buflist, &x, 1, i + 1);
	XmStringFree(x);
	if (i == cur)
		XmListSelectPos(buflist, i + 1, False);
}

static int
findbuf(const char *name)
{
	int i;

	for (i = 0; i < nbuf; i++)
		if (eqcase(bufs[i]->name, name))
			return i;
	return -1;
}

static int
newbuf(int type, const char *name)
{
	Buf *b;
	XmString x;
	int i = findbuf(name);

	if (i >= 0)
		return i;
	if (nbuf == MAXBUF)
		return 0;
	b = (Buf *)calloc(1, sizeof *b);
	if (b == NULL)
		return 0;
	b->type = type;
	put(b->name, name, sizeof b->name);
	b->ln = (char **)malloc(MAXLINES * sizeof *b->ln);
	b->rw = (short *)malloc(MAXLINES * sizeof *b->rw);
	if (b->ln == NULL || b->rw == NULL) {
		free(b->ln);
		free(b->rw);
		free(b);
		return 0;
	}
	b->follow = 1;
	bufs[nbuf] = b;
	x = listname(b);
	XmListAddItemUnselected(buflist, x, 0);
	XmStringFree(x);
	return nbuf++;
}

static void
clearbuf(Buf *b)
{
	int i;

	for (i = 0; i < b->nln; i++)
		free(b->ln[i]);
	b->nln = 0;
	b->rows = b->toprow = 0;
	b->follow = 1;
}

static void
freebuf(int i)
{
	Buf *b = bufs[i];

	if (i == 0)
		return;
	if (sel_buf == i)
		sel_on = 0, sel_buf = -1;
	else if (sel_buf > i)
		sel_buf--;
	clearbuf(b);
	free(b->ln);
	free(b->rw);
	free(b->nicks);
	free(b);
	for (; i < nbuf - 1; i++)
		bufs[i] = bufs[i + 1];
	nbuf--;
}

/* a line into buffer i, with the time in front; it may hold colours */
static void
addline(int i, const char *line)
{
	Buf *b;
	char *s, *d;
	int brk[MAXROWS + 1];
	time_t t;
	struct tm *tm;

	if (i < 0 || i >= nbuf)
		i = 0;
	b = bufs[i];
	if (b->nln == MAXLINES) {		/* the oldest tenth goes */
		int drop = MAXLINES / 10, k;

		for (k = 0; k < drop; k++) {
			b->rows -= b->rw[k];
			if (!b->follow)
				b->toprow -= b->rw[k];
			free(b->ln[k]);
		}
		memmove(b->ln, b->ln + drop, (MAXLINES - drop) * sizeof *b->ln);
		memmove(b->rw, b->rw + drop, (MAXLINES - drop) * sizeof *b->rw);
		b->nln -= drop;
		if (b->toprow < 0)
			b->toprow = 0;
		sel_dropped(i, drop);
	}
	time(&t);
	tm = localtime(&t);
	s = malloc(strlen(line) + 48);
	if (s == NULL)
		return;
	if (strncmp(line, "*** ", 4) == 0)	/* the plain stars: ours */
		sprintf(s, C_GREY "%02d:%02d" C_OFF " " STARS "%s", tm->tm_hour, tm->tm_min, line + 4);
	else
		sprintf(s, C_GREY "%02d:%02d" C_OFF " %s", tm->tm_hour, tm->tm_min, line);
	for (d = s; *d; d++)			/* one line, whatever came */
		if (*d == '\n' || *d == '\r' || *d == '\t')
			*d = ' ';
	b->ln[b->nln] = s;
	b->rows += b->rw[b->nln] = layout(s, vcols, brk);
	b->nln++;
	if (i == cur)
		view_changed();
}

/* the same, marked unread (and a mention, if it names us) when not shown */
static void
say(int i, const char *line, int mention)
{
	if (i < 0 || i >= nbuf)
		i = 0;
	addline(i, line);
	if (i != cur) {
		Buf *b = bufs[i];
		int was = b->unread * 2 + b->mention;

		b->unread = 1;
		if (mention)
			b->mention = 1;
		if (was != b->unread * 2 + b->mention) {
			relabel(i);
			stat_draw();
		}
	}
}

/* a line of xirc's own: the three stars, then the text */
static void
note(int i, const char *text)
{
	char s[1100];

	sprintf(s, STARS "%.1000s", text);
	say(i, s, 0);
}

/* --- the status bar ----------------------------------------------------- */

/* [12:34] [nick(+iw)] [#channel(+nt)] [Lag 1] [@3 +1 28] [Act: 2,5] */
static void
stat_draw(void)
{
	Window w = statda ? XtWindow(statda) : 0;
	Buf *b;
	char s[600], *p = s;
	Dimension width;
	time_t t;
	struct tm *tm;
	int i, n;

	if (!w || nbuf == 0)
		return;
	b = bufs[cur];
	time(&t);
	tm = localtime(&t);
#define L C_CYAN "[" C_WHITE
#define R C_CYAN "]" C_OFF " "
	p += sprintf(p, L "%02d:%02d" R, tm->tm_hour, tm->tm_min);
	if (me[0]) {
		p += sprintf(p, L BOLD "%.30s" BOLD, me);
		if (umode[0])
			p += sprintf(p, C_CYAN "(" C_WHITE "+%.16s" C_CYAN ")", umode);
		p += sprintf(p, R);
	} else
		p += sprintf(p, L "not connected" R);
	if (b->type == B_CHANNEL) {
		int ops = 0, voi = 0;

		p += sprintf(p, L BOLD "%.40s" BOLD, b->name);
		if (b->modes[0])
			p += sprintf(p, C_CYAN "(" C_WHITE "+%.20s" C_CYAN ")", b->modes);
		p += sprintf(p, R);
		for (i = 0; i < b->nnick; i++)
			if (b->nicks[i].pfx == '@') ops++;
			else if (b->nicks[i].pfx == '+') voi++;
		if (b->joined)
			p += sprintf(p, L C_GREEN "@" C_WHITE "%d " C_YELL "+" C_WHITE "%d " C_CYAN "n" C_WHITE "%d" R,
			    ops, voi, b->nnick);
	} else if (b->type == B_CHAT)
		p += sprintf(p, L "Query: " BOLD "%.40s" BOLD R, b->name);
	if (lag >= 0)
		p += sprintf(p, L "Lag %s%d" R, lag > 5 ? C_RED : "", lag);
	if (away)
		p += sprintf(p, L C_YELL "Away" C_WHITE " %d" R, away_msgs);
	for (i = 0, n = 0; i < nbuf; i++)
		if (bufs[i]->unread || bufs[i]->mention) {
			p += sprintf(p, "%s%s%d", n++ ? C_WHITE "," : L "Act: ",
			    bufs[i]->mention ? C_PINK : C_WHITE, i);
			if (p - s > 500)
				break;
		}
	if (n)
		p += sprintf(p, R);
#undef L
#undef R
	XtVaGetValues(statda, XmNwidth, &width, NULL);
	draw_row(w, s, 0, ((int)width - 4) / cw, 1, 0, 0, 0, STAT_BG, width);
}

static void
stat_expose(Widget w, XtPointer cd, XtPointer d)
{
	Dimension width;

	XtVaGetValues(statda, XmNwidth, &width, NULL);
	XSetForeground(dpy, vgc, pal[STAT_BG]);
	XFillRectangle(dpy, XtWindow(statda), vgc, 0, 0, width, 64);
	stat_draw();
}

static long
now_ms(void)
{
	struct timeval tv;

	gettimeofday(&tv, NULL);
	return (tv.tv_sec % 1000000L) * 1000L + tv.tv_usec / 1000L;
}

static void	send_irc(const char *line);

/* every 20 seconds: the clock in the status bar, and a PING of our own
 * to see how long the server takes */
static void
stat_timer(XtPointer cd, XtIntervalId *id)
{
	static int tick;
	char line[80];

	if (to_irc >= 0 && me[0] && ++tick % 3 == 0) {
		if (lag_sent) {			/* the last one is still out */
			lag = (int)((now_ms() - lag_sent) / 1000);
		} else {
			lag_sent = now_ms();
			sprintf(line, "/quote PING :xl%ld", lag_sent);
			send_irc(line);
		}
	}
	stat_draw();
	XtAppAddTimeOut(app, 20000, stat_timer, NULL);
}

/* --- nicks ------------------------------------------------------------- */

static int
nickcmp(const void *a, const void *b)
{
	const Nick *x = a, *y = b;
	int rx = x->pfx == '@' ? 0 : x->pfx == '+' ? 1 : 2;
	int ry = y->pfx == '@' ? 0 : y->pfx == '+' ? 1 : 2;
	const char *p, *q;

	if (rx != ry)
		return rx - ry;
	for (p = x->nick, q = y->nick; *p && tolower((unsigned char)*p) == tolower((unsigned char)*q); p++, q++)
		;
	return tolower((unsigned char)*p) - tolower((unsigned char)*q);
}

static void
shownicks(void)
{
	Buf *b = bufs[cur];
	XmString *items;
	int i;
	char s[NICKLEN + 2];

	XmListDeleteAllItems(nicklist);
	if (b->type != B_CHANNEL || b->nnick == 0)
		return;
	items = (XmString *)malloc(b->nnick * sizeof *items);
	if (items == NULL)
		return;
	for (i = 0; i < b->nnick; i++) {
		sprintf(s, "%c%s", b->nicks[i].pfx, b->nicks[i].nick);
		items[i] = XmStringCreateSimple(s);
	}
	XmListAddItems(nicklist, items, b->nnick, 0);
	for (i = 0; i < b->nnick; i++)
		XmStringFree(items[i]);
	free(items);
}

static int
findnick(Buf *b, const char *nick)
{
	int i;

	for (i = 0; i < b->nnick; i++)
		if (eqcase(b->nicks[i].nick, nick))
			return i;
	return -1;
}

static void
addnick(int bi, const char *n, int sort)
{
	Buf *b = bufs[bi];
	char pfx = ' ';

	for (; *n == '@' || *n == '+' || *n == '%' || *n == '~' || *n == '&'; n++)
		if (*n != '+')
			pfx = '@';		/* (half-ops and owners shown as ops) */
		else if (pfx == ' ')
			pfx = '+';
	if (!*n || findnick(b, n) >= 0 || b->nnick >= MAXNICK)
		return;
	if (b->nicks == NULL) {
		b->nicks = (Nick *)malloc(MAXNICK * sizeof(Nick));
		if (b->nicks == NULL)
			return;
	}
	b->nicks[b->nnick].pfx = pfx;
	b->nicks[b->nnick].host[0] = '\0';
	put(b->nicks[b->nnick].nick, n, NICKLEN);
	b->nnick++;
	if (sort) {
		qsort(b->nicks, b->nnick, sizeof(Nick), nickcmp);
		if (bi == cur)
			shownicks();
	}
}

static int
delnick(int bi, const char *n)
{
	Buf *b = bufs[bi];
	int i = findnick(b, n);

	if (i < 0)
		return 0;
	memmove(&b->nicks[i], &b->nicks[i + 1], (b->nnick - i - 1) * sizeof(Nick));
	b->nnick--;
	if (bi == cur)
		shownicks();
	return 1;
}

/* --- ircII ------------------------------------------------------------- */

static void
send_irc(const char *line)
{
	int n = strlen(line);

	if (to_irc < 0) {
		say(cur, "*** Not connected: Server, Connect... first.", 0);
		return;
	}
	if (write(to_irc, line, n) != n || write(to_irc, "\n", 1) != 1)
		say(0, "*** Could not talk to irc.", 0);
}

/* a PRIVMSG (or ACTION) to target, cut into lines the server takes */
static void
privmsg(const char *target, const char *text, int action)
{
	char line[600], piece[CHUNK + 1];
	int n = strlen(text);

	while (n > 0) {
		int k = n > CHUNK ? CHUNK : n;

		if (k < n) {			/* cut at a space, if there is one */
			int j = k;

			while (j > CHUNK / 2 && text[j] != ' ')
				j--;
			if (text[j] == ' ')
				k = j;
		}
		memcpy(piece, text, k);
		piece[k] = '\0';
		if (action)
			sprintf(line, "/describe %s %s", target, piece);
		else
			sprintf(line, "/quote PRIVMSG %s :%s", target, piece);
		send_irc(line);
		text += k;
		n -= k;
		while (*text == ' ')
			text++, n--;
	}
}

/* user@host of the nick, in every channel it is in */
static void
sethost(const char *nick, const char *host)
{
	int i, k;

	if (!host || !*host)
		return;
	for (i = 1; i < nbuf; i++)
		if (bufs[i]->type == B_CHANNEL && (k = findnick(bufs[i], nick)) >= 0)
			put(bufs[i]->nicks[k].host, host, HOSTLEN);
}

static const char *
gethost(const char *nick)
{
	int i, k;

	for (i = 1; i < nbuf; i++)
		if (bufs[i]->type == B_CHANNEL && (k = findnick(bufs[i], nick)) >= 0 &&
		    bufs[i]->nicks[k].host[0])
			return bufs[i]->nicks[k].host;
	return NULL;
}

/* http://, https:// and www. addresses in text, kept for /url */
static void
grab_urls(const char *t)
{
	const char *p = t;
	int n;

	while ((p = strpbrk(p, "hw")) != NULL) {
		if (strncmp(p, "http://", 7) && strncmp(p, "https://", 8) && strncmp(p, "www.", 4)) {
			p++;
			continue;
		}
		for (n = 0; p[n] && (unsigned char)p[n] > ' ' && n < 199; n++)
			;
		if (n > 8 && (nurl == 0 || strncmp(urls[(nurl - 1) % NURL], p, n))) {
			memcpy(urls[nurl % NURL], p, n);
			urls[nurl % NURL][n] = '\0';
			nurl++;
		}
		p += n;
	}
}

/* who wrote to us last: what Tab on an empty line offers */
static void
msgtab_add(const char *nick)
{
	int i;

	for (i = 0; i < nmsgtab; i++)
		if (eqcase(msgtab[i], nick))
			break;
	if (i == nmsgtab && nmsgtab < NMSGTAB)
		nmsgtab++;
	if (i == NMSGTAB)
		i--;
	memmove(msgtab[1], msgtab[0], i * NICKLEN);
	put(msgtab[0], nick, NICKLEN);
	msgtab_at = 0;
}

/* the channel's people, as a table in brackets */
static void
names_table(int bi)
{
	Buf *b = bufs[bi];
	char line[600], *p;
	int i, per = (vcols - 6) / 14, ops = 0, voi = 0;

	if (per < 1) per = 1;
	if (per > 8) per = 8;
	for (i = 0; i < b->nnick; i++)
		if (b->nicks[i].pfx == '@') ops++;
		else if (b->nicks[i].pfx == '+') voi++;
	sprintf(line, C_TEAL "[" C_WHITE "Users" C_TEAL "(" C_CYAN "%.40s" C_TEAL ":" C_WHITE "%d" C_TEAL ")]" C_OFF,
	    b->name, b->nnick);
	say(bi, line, 0);
	for (i = 0, p = line; i < b->nnick && i < 120; i++) {
		p += sprintf(p, C_TEAL "[" "%s%c" C_OFF "%-10.10s" C_TEAL "]" C_OFF " ",
		    b->nicks[i].pfx == '@' ? C_GREEN : C_YELL, b->nicks[i].pfx, b->nicks[i].nick);
		if ((i + 1) % per == 0 || i == b->nnick - 1) {
			say(bi, line, 0);
			p = line;
		}
	}
	if (b->nnick > 120)
		say(bi, C_GREY "(the rest are in the list on the right)", 0);
	sprintf(line, STARS "%.40s: " C_WHITE "%d" C_OFF " ops, " C_WHITE "%d" C_OFF " voiced, " C_WHITE "%d" C_OFF " others",
	    b->name, ops, voi, b->nnick - ops - voi);
	say(bi, line, 0);
}

/* the channel's modes without arguments, after a change */
static void
chan_modes(Buf *b, const char *m)
{
	int on = 1;
	char *q;

	for (; *m; m++) {
		if (*m == '+' || *m == '-') {
			on = *m == '+';
			continue;
		}
		if (strchr("ovhbeIqa", *m))
			continue;
		q = strchr(b->modes, *m);
		if (on && !q && strlen(b->modes) < sizeof b->modes - 1) {
			int n = strlen(b->modes);

			b->modes[n] = *m;
			b->modes[n + 1] = '\0';
		} else if (!on && q)
			memmove(q, q + 1, strlen(q));
	}
}

/* a line of the whois box */
static void
whois_line(int first, const char *label, const char *text)
{
	char line[1100];

	if (first)
		say(cur, C_TEAL ".---------" C_CYAN "-- -" C_WHITE "-  -" C_TEAL "----------" C_CYAN "--- --" C_WHITE " -  -", 0);
	sprintf(line, C_TEAL "| " C_WHITE "%-9s" C_TEAL ": " C_OFF "%.1000s", label, text);
	say(cur, line, 0);
}

/* the IRC line s (without the tag) */
static void
from_server(char *s)
{
	char *prefix = NULL, *cmd, *arg[16], *nick, *p;
	const char *uh;
	char who[NICKLEN], line[1400];
	int na = 0, i, b;

	if (*s == ':')
		s++;
	/* ircII hands raw_irc "PREFIX COMMAND ARGS", or "* COMMAND ARGS" for a
	 * line without a prefix */
	prefix = s;
	if ((p = strchr(s, ' ')) == NULL)
		return;
	*p++ = '\0';
	cmd = p;
	if ((p = strchr(cmd, ' ')) != NULL) {
		*p++ = '\0';
		while (p && *p && na < 15) {
			if (*p == ':') {
				arg[na++] = p + 1;
				break;
			}
			arg[na++] = p;
			if ((p = strchr(p, ' ')) != NULL) {
				*p++ = '\0';
				while (*p == ' ')
					p++;
			}
		}
	}
	arg[na] = NULL;
	put(who, prefix, sizeof who);
	if ((nick = strchr(who, '!')) != NULL)
		*nick = '\0';
	nick = who;
	uh = strchr(prefix, '!') ? strchr(prefix, '!') + 1 : "";

	if (strcmp(cmd, "001") == 0 && na > 0) {
		put(me, arg[0], sizeof me);
		umode[0] = '\0';
		lag = -1;
		lag_sent = 0;
		sprintf(line, STARS "Connected to " C_WHITE "%.100s" C_OFF " as " C_PINK "%s", prefix, me);
		say(0, line, 0);
		XtVaSetValues(top, XmNtitle, "xirc", NULL);
		if (cf_chans[0]) {
			sprintf(line, "/quote JOIN %.500s", cf_chans);
			send_irc(line);
		}
		stat_draw();
	} else if (strcmp(cmd, "PRIVMSG") == 0 && na > 1) {
		char *t = arg[1];
		int act = 0, ment, chan = ischan(arg[0]);

		if (*t == '\001') {
			if (strncmp(t, "\001ACTION ", 8) != 0) {
				/* the other CTCPs: ircII answers, we say who asked */
				if ((p = strchr(t + 1, '\001')) != NULL)
					*p = '\0';
				sprintf(line, C_BLUE ">" C_TEAL ">" C_CYAN ">" C_OFF " " C_PINK "%s" C_OFF " [" C_PURP "%.80s" C_OFF "] requested " C_WHITE "%.40s" C_OFF " from %.60s",
				    nick, uh, t + 1, arg[0]);
				say(chan && findbuf(arg[0]) >= 0 ? findbuf(arg[0]) : 0, line, 0);
				return;
			}
			act = 1;
			t += 8;
			if ((p = strchr(t, '\001')) != NULL)
				*p = '\0';
		}
		if (chan)
			b = newbuf(B_CHANNEL, arg[0]);
		else
			b = newbuf(B_CHAT, nick);
		sethost(nick, uh);
		grab_urls(t);
		ment = me[0] && (strstr(t, me) != NULL || !chan);
		if (act)
			sprintf(line, C_WHITE "* " C_PINK "%s" C_OFF " %.1000s", nick, t);
		else if (!chan)
			sprintf(line, C_TEAL "[" C_PINK "%s" C_TEAL "(" C_PURP "%.80s" C_TEAL ")]" C_OFF " %.1000s", nick, uh, t);
		else if (ment)
			sprintf(line, C_BLUE "<" C_YELL BOLD "%s" BOLD C_BLUE ">" C_OFF " %.1000s", nick, t);
		else
			sprintf(line, C_BLUE "<" C_WHITE "%s" C_BLUE ">" C_OFF " %.1000s", nick, t);
		say(b, line, ment);
		if (!chan) {
			msgtab_add(nick);
			if (away) {
				away_msgs++;
				stat_draw();
			}
		}
	} else if (strcmp(cmd, "NOTICE") == 0 && na > 1) {
		if (strchr(prefix, '!') == NULL || !me[0])
			b = 0;			/* from a server */
		else if (ischan(arg[0]))
			b = newbuf(B_CHANNEL, arg[0]);
		else if ((b = findbuf(nick)) < 0)
			b = cur;
		if (arg[1][0] == '\001') {	/* a CTCP's answer */
			char *t = arg[1] + 1, *v;

			if ((p = strchr(t, '\001')) != NULL)
				*p = '\0';
			if ((v = strchr(t, ' ')) != NULL)
				*v++ = '\0';
			if (strcmp(t, "PING") == 0 && v) {
				long d = (long)time(NULL) - atol(v);

				sprintf(line, STARS "CTCP " C_WHITE "PING" C_OFF " reply from " C_PINK "%s" C_OFF ": %ld second%s",
				    nick, d < 0 ? 0 : d, d == 1 ? "" : "s");
			} else
				sprintf(line, STARS "CTCP " C_WHITE "%.40s" C_OFF " reply from " C_PINK "%s" C_OFF ": %.800s",
				    t, nick, v ? v : "");
			say(cur, line, 0);
			return;
		}
		if (b == 0 && strchr(prefix, '!') == NULL)
			sprintf(line, C_GREY "-" C_TEAL "%.60s" C_GREY "-" C_OFF " %.1000s", nick, arg[1]);
		else
			sprintf(line, C_GREY "-" C_PINK "%s" C_GREY "(" C_PURP "%.80s" C_GREY ")-" C_OFF " %.1000s", nick, uh, arg[1]);
		say(b, line, 0);
	} else if (strcmp(cmd, "JOIN") == 0 && na > 0) {
		b = newbuf(B_CHANNEL, arg[0]);
		if (eqcase(nick, me)) {
			bufs[b]->joined = 1;
			bufs[b]->nnick = 0;
			bufs[b]->names_open = 0;
			bufs[b]->modes[0] = '\0';
			sprintf(line, STARS C_PINK "%s" C_OFF " [" C_PURP "%.80s" C_OFF "] has joined " C_WHITE "%.60s", nick, uh, arg[0]);
			say(b, line, 0);
			show(b);
			sprintf(line, "/quote MODE %.60s", arg[0]);
			send_irc(line);
		} else {
			sprintf(line, STARS C_CYAN "%s" C_OFF " [" C_PURP "%.80s" C_OFF "] has joined " C_WHITE "%.60s", nick, uh, arg[0]);
			say(b, line, 0);
			addnick(b, nick, 1);
			sethost(nick, uh);
			if (b == cur)
				stat_draw();
		}
	} else if (strcmp(cmd, "PART") == 0 && na > 0) {
		if ((b = findbuf(arg[0])) < 0)
			return;
		sprintf(line, STARS C_CYAN "%s" C_OFF " [" C_PURP "%.80s" C_OFF "] has left " C_WHITE "%.60s" C_OFF " [%.300s]",
		    nick, uh, arg[0], na > 1 ? arg[1] : "");
		say(b, line, 0);
		if (eqcase(nick, me)) {
			bufs[b]->joined = 0;
			bufs[b]->nnick = 0;
			if (b == cur)
				shownicks();
		} else
			delnick(b, nick);
		if (b == cur)
			stat_draw();
	} else if (strcmp(cmd, "QUIT") == 0) {
		sprintf(line, STARS "SignOff " C_CYAN "%s" C_OFF ": (" C_GREY "%.300s" C_OFF ")", nick, na > 0 ? arg[0] : "");
		for (i = 1; i < nbuf; i++)
			if ((bufs[i]->type == B_CHANNEL && delnick(i, nick)) ||
			    (bufs[i]->type == B_CHAT && eqcase(bufs[i]->name, nick)))
				say(i, line, 0);
		stat_draw();
	} else if (strcmp(cmd, "NICK") == 0 && na > 0) {
		int mine = eqcase(nick, me);

		sprintf(line, STARS C_CYAN "%s" C_OFF " is now known as " C_WHITE "%.60s", nick, arg[0]);
		if (mine) {
			put(me, arg[0], sizeof me);
			say(0, line, 0);
			stat_draw();
		}
		for (i = 1; i < nbuf; i++) {
			Buf *bb = bufs[i];
			int k;

			if (bb->type == B_CHANNEL && (k = findnick(bb, nick)) >= 0) {
				put(bb->nicks[k].nick, arg[0], NICKLEN);
				qsort(bb->nicks, bb->nnick, sizeof(Nick), nickcmp);
				if (i == cur)
					shownicks();
				say(i, line, 0);
			} else if (bb->type == B_CHAT && eqcase(bb->name, nick)) {
				put(bb->name, arg[0], sizeof bb->name);
				relabel(i);
				say(i, line, 0);
			}
		}
	} else if (strcmp(cmd, "KICK") == 0 && na > 1) {
		if ((b = findbuf(arg[0])) < 0)
			return;
		sprintf(line, STARS C_WHITE "%.60s" C_OFF " was kicked off " C_WHITE "%.60s" C_OFF " by " C_CYAN "%s" C_OFF " (" C_GREY "%.300s" C_OFF ")",
		    arg[1], arg[0], nick, na > 2 ? arg[2] : "");
		say(b, line, eqcase(arg[1], me));
		if (eqcase(arg[1], me)) {
			bufs[b]->joined = 0;
			bufs[b]->nnick = 0;
			if (b == cur)
				shownicks();
			if (cf_rejoin) {
				sprintf(line, "/quote JOIN %.60s", arg[0]);
				send_irc(line);
				note(b, "Rejoining (/set rejoin off stops this).");
			}
		} else
			delnick(b, arg[1]);
		if (b == cur)
			stat_draw();
	} else if (strcmp(cmd, "TOPIC") == 0 && na > 1) {
		b = newbuf(B_CHANNEL, arg[0]);
		put(bufs[b]->topic, arg[1], sizeof bufs[b]->topic);
		plain(bufs[b]->topic);
		if (b == cur)
			XmTextFieldSetString(topicw, bufs[b]->topic);
		sprintf(line, STARS "Topic (" C_WHITE "%.60s" C_OFF "): changed by " C_CYAN "%s" C_OFF ": %.1000s", arg[0], nick, arg[1]);
		say(b, line, 0);
	} else if (strcmp(cmd, "332") == 0 && na > 2) {
		b = newbuf(B_CHANNEL, arg[1]);
		put(bufs[b]->topic, arg[2], sizeof bufs[b]->topic);
		plain(bufs[b]->topic);
		if (b == cur)
			XmTextFieldSetString(topicw, bufs[b]->topic);
		sprintf(line, STARS "Topic (" C_WHITE "%.60s" C_OFF "): %.1000s", arg[1], arg[2]);
		say(b, line, 0);
	} else if (strcmp(cmd, "333") == 0 && na > 3) {
		time_t t = (time_t)atol(arg[3]);
		char when[40];

		if ((b = findbuf(arg[1])) < 0)
			return;
		strftime(when, sizeof when, "%a %b %d %H:%M %Y", localtime(&t));
		if ((p = strchr(arg[2], '!')) != NULL)
			*p = '\0';
		sprintf(line, STARS "Topic (" C_WHITE "%.60s" C_OFF "): set by " C_CYAN "%.40s" C_OFF " at " C_WHITE "%s", arg[1], arg[2], when);
		say(b, line, 0);
	} else if (strcmp(cmd, "331") == 0 && na > 1) {
		if ((b = findbuf(arg[1])) >= 0)
			note(b, "No topic is set.");
	} else if (strcmp(cmd, "353") == 0 && na > 3) {
		Buf *bb;

		b = newbuf(B_CHANNEL, arg[2]);
		bb = bufs[b];
		if (!bb->names_open) {		/* a new list: start afresh */
			bb->nnick = 0;
			bb->names_open = 1;
		}
		for (p = strtok(arg[3], " "); p; p = strtok(NULL, " "))
			addnick(b, p, 0);
	} else if (strcmp(cmd, "366") == 0 && na > 1) {
		if ((b = findbuf(arg[1])) < 0)
			return;
		bufs[b]->names_open = 0;
		qsort(bufs[b]->nicks, bufs[b]->nnick, sizeof(Nick), nickcmp);
		if (b == cur)
			shownicks();
		names_table(b);
		if (b == cur)
			stat_draw();
	} else if (strcmp(cmd, "324") == 0 && na > 2) {
		if ((b = findbuf(arg[1])) < 0)
			return;
		bufs[b]->modes[0] = '\0';
		chan_modes(bufs[b], arg[2]);
		if (b == cur)
			stat_draw();
	} else if (strcmp(cmd, "329") == 0) {
		/* when the channel was made: not shown */
	} else if (strcmp(cmd, "221") == 0 && na > 1) {
		put(umode, arg[1] + (arg[1][0] == '+'), sizeof umode);
		stat_draw();
	} else if (strcmp(cmd, "MODE") == 0 && na > 1 && !ischan(arg[0])) {
		if (eqcase(arg[0], me)) {	/* ours: +i, -w ... */
			Buf t;

			put(t.modes, umode, sizeof t.modes);
			chan_modes(&t, arg[1]);
			put(umode, t.modes, sizeof umode);
			sprintf(line, STARS "Mode change [" C_WHITE "%.40s" C_OFF "] for user " C_PINK "%s", arg[1], me);
			say(0, line, 0);
			stat_draw();
		}
	} else if (strcmp(cmd, "MODE") == 0 && na > 1 && ischan(arg[0])) {
		char *m = arg[1];
		int on = 1, ai = 2;

		if ((b = findbuf(arg[0])) < 0)
			return;
		line[0] = '\0';
		for (i = 1; i < na; i++) {
			if (i > 1)
				strcat(line, " ");
			strncat(line, arg[i], 100);
		}
		{
			char out[1500];

			sprintf(out, STARS "mode/" C_CYAN "%.60s" C_OFF " [" C_WHITE "%.1100s" C_OFF "] by " C_WHITE "%s", arg[0], line, nick);
			say(b, out, 0);
		}
		chan_modes(bufs[b], arg[1]);
		for (; *m; m++) {		/* +o, -o, +v, -v */
			if (*m == '+' || *m == '-') {
				on = *m == '+';
				continue;
			}
			if (strchr("ovhbkleIq", *m) == NULL || ai >= na)
				continue;
			if (*m == 'l' && !on)
				continue;
			if (*m == 'o' || *m == 'v') {
				Buf *bb = bufs[b];
				int k = findnick(bb, arg[ai]);

				if (k >= 0) {
					if (on)
						bb->nicks[k].pfx = *m == 'o' ? '@' :
						    bb->nicks[k].pfx == '@' ? '@' : '+';
					else if ((*m == 'o' && bb->nicks[k].pfx == '@') ||
					    (*m == 'v' && bb->nicks[k].pfx == '+'))
						bb->nicks[k].pfx = ' ';
					qsort(bb->nicks, bb->nnick, sizeof(Nick), nickcmp);
					if (b == cur)
						shownicks();
				}
			}
			ai++;
		}
		if (b == cur)
			stat_draw();
	} else if (strcmp(cmd, "INVITE") == 0 && na > 1) {
		sprintf(line, STARS C_CYAN "%s" C_OFF " [" C_PURP "%.80s" C_OFF "] invites you to " C_WHITE "%.200s" C_OFF " (/j %.200s)", nick, uh, arg[1], arg[1]);
		say(cur, line, 1);
	} else if (strcmp(cmd, "PONG") == 0) {
		if (na > 1 && strncmp(arg[na - 1], "xl", 2) == 0 && lag_sent) {
			lag = (int)((now_ms() - atol(arg[na - 1] + 2) + 500) / 1000);
			if (lag < 0)
				lag = 0;
			lag_sent = 0;
			stat_draw();
		}
	} else if (strcmp(cmd, "311") == 0 && na > 5) {	/* whois: nick user host * :name */
		sprintf(line, C_PINK "%.40s" C_OFF " (" C_PURP "%.60s@%.100s" C_OFF ")", arg[1], arg[2], arg[3]);
		whois_line(1, "nick", line);
		whois_line(0, "ircname", arg[5]);
	} else if (strcmp(cmd, "314") == 0 && na > 5) {	/* whowas */
		sprintf(line, C_PINK "%.40s" C_OFF " was (" C_PURP "%.60s@%.100s" C_OFF ")", arg[1], arg[2], arg[3]);
		whois_line(1, "nick", line);
		whois_line(0, "ircname", arg[5]);
	} else if (strcmp(cmd, "319") == 0 && na > 2) {
		whois_line(0, "channels", arg[2]);
	} else if (strcmp(cmd, "312") == 0 && na > 3) {
		sprintf(line, "%.100s (%.300s)", arg[2], arg[3]);
		whois_line(0, "server", line);
	} else if (strcmp(cmd, "301") == 0 && na > 2) {
		whois_line(0, "away", arg[2]);
	} else if (strcmp(cmd, "313") == 0 && na > 2) {
		whois_line(0, "operator", arg[2]);
	} else if ((strcmp(cmd, "330") == 0 || strcmp(cmd, "338") == 0 || strcmp(cmd, "378") == 0) && na > 2) {
		if (strcmp(cmd, "330") == 0)
			whois_line(0, "account", arg[2]);
		else {
			sprintf(line, "%.300s%s%.200s", na > 3 ? arg[2] : "", na > 3 ? " " : "", arg[na - 1]);
			whois_line(0, "host", line);
		}
	} else if (strcmp(cmd, "671") == 0 && na > 2) {
		whois_line(0, "secure", arg[2]);
	} else if (strcmp(cmd, "317") == 0 && na > 2) {
		long idle = atol(arg[2]);
		time_t on = na > 4 ? (time_t)atol(arg[3]) : 0;
		char when[40];

		when[0] = '\0';
		if (on)
			strftime(when, sizeof when, "%a %b %d %H:%M", localtime(&on));
		sprintf(line, "%ld hours %ld mins %ld secs%s%s%s", idle / 3600, idle / 60 % 60, idle % 60,
		    on ? " (signon: " : "", when, on ? ")" : "");
		whois_line(0, "idle", line);
	} else if (strcmp(cmd, "318") == 0 || strcmp(cmd, "369") == 0) {
		say(cur, C_TEAL "`---------" C_CYAN "-- -" C_WHITE "-  -", 0);
	} else if (strcmp(cmd, "305") == 0) {
		away = 0;
		sprintf(line, "You are no longer marked as away (%d message%s came while you were).",
		    away_msgs, away_msgs == 1 ? "" : "s");
		note(cur, line);
		stat_draw();
	} else if (strcmp(cmd, "306") == 0) {
		away = 1;
		away_msgs = 0;
		note(cur, "You have been marked as being away.");
		stat_draw();
	} else if (strcmp(cmd, "ERROR") == 0) {
		sprintf(line, STARS C_RED "Server: " C_OFF "%.1000s", na > 0 ? arg[0] : "");
		say(0, line, 0);
	}
	/* the other numerics: ircII shows them itself, untagged */
}

static void
from_irc_line(char *s)
{
	if (strncmp(s, TAG, sizeof TAG - 1) == 0)
		from_server(s + sizeof TAG - 1);
	else if (strstr(s, "PONG received from") != NULL)
		;			/* ircII on the answer to our lag PING */
	else if (*s)
		say(cur, s, 0);
}

static void
irc_gone(int reaped)
{
	int st, i;

	if (in_id) {
		XtRemoveInput(in_id);
		in_id = 0;
	}
	if (from_irc >= 0)
		close(from_irc);
	if (to_irc >= 0)
		close(to_irc);
	from_irc = to_irc = -1;
	if (child > 0 && !reaped)
		waitpid(child, &st, 0);
	child = -1;
	me[0] = '\0';
	umode[0] = '\0';
	lag = -1;
	lag_sent = 0;
	away = 0;
	for (i = 1; i < nbuf; i++)
		if (bufs[i]->type == B_CHANNEL) {
			bufs[i]->joined = 0;
			bufs[i]->nnick = 0;
		}
	shownicks();
	note(0, "Disconnected. Server, Connect... to connect again.");
	if (cur != 0)
		note(cur, "Disconnected.");
	stat_draw();
	XtVaSetValues(top, XmNtitle, "xirc (not connected)", NULL);
}

static void
readable(XtPointer cd, int *fd, XtInputId *id)
{
	int n = read(from_irc, inbuf + inlen, sizeof inbuf - inlen - 1);
	char *s, *nl;

	if (n <= 0) {
		if (n < 0 && errno == EINTR)
			return;
		if (inlen > 0) {
			inbuf[inlen] = '\0';
			from_irc_line(inbuf);
			inlen = 0;
		}
		irc_gone(0);
		return;
	}
	inlen += n;
	inbuf[inlen] = '\0';
	s = inbuf;
	while ((nl = strchr(s, '\n')) != NULL) {
		*nl = '\0';
		if (nl > s && nl[-1] == '\r')
			nl[-1] = '\0';
		from_irc_line(s);
		s = nl + 1;
	}
	inlen -= s - inbuf;
	memmove(inbuf, s, inlen);
	if (inlen == sizeof inbuf - 1) {	/* a line too long: show it cut */
		inbuf[inlen] = '\0';
		from_irc_line(inbuf);
		inlen = 0;
	}
}

static int
write_script(void)
{
	FILE *f;

	sprintf(script_path, "/var/tmp/xirc%ld.irc", (long)getpid());
	f = fopen(script_path, "w");
	if (f == NULL)
		return -1;
	fputs(script_text, f);
	fclose(f);
	return 0;
}

static int
seeded(void)
{
	char p[300];
	const char *h = getenv("MANX_HOME");
	struct stat st;

	if (h && *h)
		sprintf(p, "%.280s/seed", h);
	else {
		h = getenv("HOME");
		sprintf(p, "%.280s/.manx/seed", h && strcmp(h, "/") ? h : "");
	}
	return stat(p, &st) == 0;
}

static void
connect_irc(void)
{
	int up[2], down[2];
	char server[200], line[300];
	char *argv[16];
	int ac = 0;
	static char namevar[200];

	if (child > 0)
		disconnect_irc();
	if (!cf_nick[0]) {
		say(0, "*** No nickname: Server, Connect...", 0);
		return;
	}
	if (cf_tls && !seeded()) {
		say(0, "*** TLS needs a random seed, made once: in a terminal, run", 0);
		say(0, "***     manxtrust seed", 0);
		say(0, "*** and type random keys until the bar is full; then connect again.", 0);
		say(0, "*** (Or connect without TLS, to a server's plain port.)", 0);
		show(0);
		return;
	}
	if (script_path[0] == '\0' && write_script() < 0) {
		say(0, "*** Could not write the script for irc in /var/tmp.", 0);
		return;
	}
	if (pipe(up) < 0 || pipe(down) < 0) {
		say(0, "*** No pipes.", 0);
		return;
	}
	sprintf(server, "%.150s:%d", cf_server, cf_port);
	argv[ac++] = ircprog;
	argv[ac++] = "-d";
	argv[ac++] = "-b";
	argv[ac++] = "-l";
	argv[ac++] = script_path;
	if (!cf_tls) {
		argv[ac++] = "-e";
		argv[ac++] = "irc";
		argv[ac++] = "off";
	}
	argv[ac++] = cf_nick;
	argv[ac++] = server;
	argv[ac] = NULL;
	if (cf_name[0]) {
		sprintf(namevar, "IRCNAME=%.180s", cf_name);
		putenv(namevar);
	}
	child = fork();
	if (child < 0) {
		say(0, "*** Could not start irc.", 0);
		close(up[0]); close(up[1]); close(down[0]); close(down[1]);
		return;
	}
	if (child == 0) {
		dup2(down[0], 0);
		dup2(up[1], 1);
		dup2(up[1], 2);
		close(up[0]); close(up[1]); close(down[0]); close(down[1]);
		putenv("TERM=dumb");
		execvp(argv[0], argv);
		printf("*** Could not run %s: is ircII installed?\n", argv[0]);
		_exit(127);
	}
	close(up[1]);
	close(down[0]);
	from_irc = up[0];
	to_irc = down[1];
	fcntl(to_irc, F_SETFD, 1);
	fcntl(from_irc, F_SETFD, 1);
	inlen = 0;
	in_id = XtAppAddInput(app, from_irc, (XtPointer)XtInputReadMask, readable, NULL);
	sprintf(line, "*** Connecting to %.150s as %s%s...", server, cf_nick,
	    cf_tls ? " with TLS (the handshake takes a while on a 68030)" : "");
	say(0, line, 0);
	XtVaSetValues(top, XmNtitle, "xirc (connecting)", NULL);
}

/* /quit to ircII, a few seconds for it to go, then SIGTERM */
static void
disconnect_irc(void)
{
	int st, i, gone = 0;

	if (child <= 0)
		return;
	send_irc("/quit");
	if (to_irc >= 0) {
		close(to_irc);
		to_irc = -1;
	}
	for (i = 0; i < 4 && !gone; i++) {
		if (waitpid(child, &st, WNOHANG) == child)
			gone = 1;
		else
			sleep(1);
	}
	if (!gone) {
		kill(child, SIGTERM);
		waitpid(child, &st, 0);
	}
	irc_gone(1);
}

static void	save_rc(void);

/* --- what is typed ----------------------------------------------------- */

static void
remember(const char *s)
{
	if (nhist == HIST) {
		free(hist[0]);
		memmove(hist, hist + 1, (HIST - 1) * sizeof *hist);
		nhist--;
	}
	hist[nhist++] = copystr(s);
	hpos = nhist;
}

static const char *
chan_or_say(void)
{
	Buf *b = bufs[cur];

	if (b->type != B_CHANNEL) {
		note(cur, "That needs a channel: pick one on the left.");
		return NULL;
	}
	return b->name;
}

/* the first word of *rest into w, *rest moved past it and its spaces */
static void
word_of(char **rest, char *w, int n)
{
	int i = 0;
	char *r = *rest;

	for (; *r && *r != ' ' && i < n - 1; r++)
		w[i++] = *r;
	w[i] = '\0';
	while (*r && *r != ' ')
		r++;
	while (*r == ' ')
		r++;
	*rest = r;
}

/* what we said, as it shows on our side */
static void
echo_said(int bi, const char *target, const char *text, int action)
{
	char line[900];

	if (action)
		sprintf(line, C_WHITE "* " C_PURP "%s" C_OFF " %.700s", me, text);
	else if (bufs[bi]->type == B_CHAT)
		sprintf(line, C_TEAL "[" C_RED "msg" C_TEAL "(" C_PINK "%.40s" C_TEAL ")]" C_OFF " %.700s", target, text);
	else
		sprintf(line, C_PURP "<" C_WHITE "%s" C_PURP ">" C_OFF " %.700s", me, text);
	addline(bi, line);
}

/* *!*user@*.domain for a nick whose user@host is known, nick!*@* else */
static void
banmask(const char *nick, char *mask)
{
	const char *uh = gethost(nick), *at, *h, *dot;

	if (!uh || (at = strchr(uh, '@')) == NULL) {
		sprintf(mask, "%.40s!*@*", nick);
		return;
	}
	h = at + 1;
	dot = strchr(h, '.');
	if (*uh == '~')
		uh++;
	/* a name: its first part left out; an address, or a name of two
	 * parts, whole */
	if (dot && strchr(dot + 1, '.') && !isdigit((unsigned char)h[strlen(h) - 1]))
		sprintf(mask, "*!*%.*s@*%.80s", (int)(at - uh) > 10 ? 10 : (int)(at - uh), uh, dot);
	else
		sprintf(mask, "*!*%.*s@%.80s", (int)(at - uh) > 10 ? 10 : (int)(at - uh), uh, h);
}

static const char *help_text[] = {
	C_WHITE "Talking" C_OFF "   /j #chan  /l [why]  /cycle  /m nick text  /q nick  /me does  /t [topic]",
	C_WHITE "People" C_OFF "    /wi nick  /wii nick  /ww nick  /ver nick  /ping nick  /invite nick",
	C_WHITE "Ops" C_OFF "       /op  /dop  /v  /dv nick...  /k nick [why]  /kb nick [why]  /ban nick  /unban mask  /c modes",
	C_WHITE "You" C_OFF "       /nick new  /away [why]  /back  /umode +i  /sv",
	C_WHITE "Window" C_OFF "    /clear  /close  /n  /url  /set rejoin on|off  Shift+Up/Down or PgUp/PgDn  Alt+1..9",
	C_WHITE "Keys" C_OFF "      Tab finishes a nick; on an empty line it starts /msg to who wrote last",
	"Anything else goes to ircII as typed: /ignore, /notify, /dcc, /list, /help ...",
	NULL
};

static void
banner(int bi)
{
	static const char *art[] = {
		C_BLUE  "        _          ",
		C_BLUE  " __  __(_)_ __ ___ ",
		C_TEAL  " \\ \\/ /| | '__/ __|",
		C_CYAN  "  >  < | | | | (__ ",
		C_WHITE " /_/\\_\\|_|_|  \\___|",
		NULL
	};
	int i;

	for (i = 0; art[i]; i++)
		say(bi, art[i], 0);
	say(bi, STARS "xirc " C_WHITE VERSION C_OFF ": ircII in colour for Atari System V. " C_WHITE "/bhelp" C_OFF " lists the commands.", 0);
}

static void
typed(char *s)
{
	char line[700], word[40], who[64], *rest;
	Buf *b = bufs[cur];
	const char *c;
	int i;

	if (*s == '\0')
		return;
	remember(s);
	b->follow = 1;
	if (s[0] != '/' || s[1] == '/') {	/* text ("//x" sends "/x") */
		if (s[0] == '/')
			s++;
		if (b->type == B_STATUS) {
			note(0, "This is the status window: /j #channel, or pick a channel on the left.");
			return;
		}
		if (to_irc < 0) {
			note(cur, "Not connected.");
			return;
		}
		privmsg(b->name, s, 0);
		echo_said(cur, b->name, s, 0);
		return;
	}
	/* a command: the first word, lower case */
	for (i = 0, rest = s + 1; *rest && *rest != ' ' && i < (int)sizeof word - 1; rest++)
		word[i++] = tolower((unsigned char)*rest);
	word[i] = '\0';
	while (*rest == ' ')
		rest++;
#define IS(a)		(strcmp(word, a) == 0)
#define IS2(a, b)	(IS(a) || IS(b))

	if (IS("me")) {
		if (b->type == B_STATUS)
			return;
		privmsg(b->name, rest, 1);
		echo_said(cur, b->name, rest, 1);
	} else if (IS2("msg", "m") || IS2("query", "q")) {
		word_of(&rest, who, sizeof who);
		if (!who[0])
			return;
		i = newbuf(ischan(who) ? B_CHANNEL : B_CHAT, who);
		if (word[0] == 'q' || !*rest)
			show(i);
		if (*rest) {
			privmsg(who, rest, 0);
			echo_said(i, who, rest, 0);
		}
	} else if (IS2("j", "join")) {
		if (!*rest)
			return;
		sprintf(line, "/quote JOIN %s%.200s", ischan(rest) ? "" : "#", rest);
		send_irc(line);
	} else if (IS2("part", "leave") || IS2("l", "p")) {
		if (ischan(rest))
			word_of(&rest, who, sizeof who);
		else {
			if ((c = chan_or_say()) == NULL)
				return;
			put(who, c, sizeof who);
		}
		sprintf(line, "/quote PART %s :%.300s", who, rest);
		send_irc(line);
	} else if (IS("cycle")) {
		if ((c = chan_or_say()) == NULL)
			return;
		sprintf(line, "/quote PART %s :", c);
		send_irc(line);
		sprintf(line, "/quote JOIN %s", c);
		send_irc(line);
	} else if (IS("close")) {
		if (cur == 0)
			return;
		if (b->type == B_CHANNEL && b->joined) {
			sprintf(line, "/quote PART %s :", b->name);
			send_irc(line);
		}
		i = cur;
		XmListDeletePos(buflist, i + 1);
		freebuf(i);
		cur = -1;
		show(i - 1);
	} else if (IS2("topic", "t")) {
		if ((c = chan_or_say()) == NULL)
			return;
		if (*rest)
			sprintf(line, "/quote TOPIC %s :%.500s", c, rest);
		else
			sprintf(line, "/quote TOPIC %s", c);
		send_irc(line);
	} else if (IS2("kick", "k") || IS2("kb", "bk") || IS("kickban")) {
		char mask[160];

		if ((c = chan_or_say()) == NULL)
			return;
		word_of(&rest, who, sizeof who);
		if (!who[0])
			return;
		if (word[0] != 'k' || word[1] == 'b' || word[4] == 'b') {
			banmask(who, mask);
			sprintf(line, "/quote MODE %s -o+b %s %s", c, who, mask);
			send_irc(line);
		}
		sprintf(line, "/quote KICK %s %s :%.300s", c, who, *rest ? rest : who);
		send_irc(line);
	} else if (IS("ban")) {
		char mask[160];

		if ((c = chan_or_say()) == NULL)
			return;
		if (!*rest) {
			sprintf(line, "/quote MODE %s +b", c);
			send_irc(line);
			return;
		}
		word_of(&rest, who, sizeof who);
		if (strchr(who, '!') || strchr(who, '@') || strchr(who, '*'))
			put(mask, who, sizeof mask);
		else
			banmask(who, mask);
		sprintf(line, "/quote MODE %s +b %s", c, mask);
		send_irc(line);
	} else if (IS("unban")) {
		if ((c = chan_or_say()) == NULL || !*rest)
			return;
		sprintf(line, "/quote MODE %s -b %.200s", c, rest);
		send_irc(line);
	} else if (IS("op") || IS2("deop", "dop") || IS2("voice", "v") || IS2("devoice", "dv")) {
		char flags[8];
		int n;

		if ((c = chan_or_say()) == NULL || !*rest)
			return;
		/* up to four nicks a line, as servers take them */
		while (*rest) {
			char names[300];

			names[0] = '\0';
			for (n = 0; n < 4 && *rest; n++) {
				word_of(&rest, who, sizeof who);
				strcat(names, " ");
				strcat(names, who);
			}
			flags[0] = word[0] == 'd' ? '-' : '+';
			for (i = 0; i < n; i++)
				flags[i + 1] = strchr(word, 'o') ? 'o' : 'v';
			flags[n + 1] = '\0';
			sprintf(line, "/quote MODE %s %s%s", c, flags, names);
			send_irc(line);
		}
	} else if (IS("c")) {
		if ((c = chan_or_say()) == NULL)
			return;
		sprintf(line, "/quote MODE %s %.300s", c, rest);
		send_irc(line);
	} else if (IS("umode")) {
		if (!me[0])
			return;
		sprintf(line, "/quote MODE %s %.40s", me, rest);
		send_irc(line);
	} else if (IS2("names", "n") && !*rest) {
		if ((c = chan_or_say()) == NULL)
			return;
		sprintf(line, "/quote NAMES %s", c);
		send_irc(line);
	} else if (IS2("wi", "whois") || IS("wii") || IS2("ww", "whowas")) {
		const char *n = *rest ? rest : b->type == B_CHAT ? b->name : me;

		word_of((char **)&n, who, sizeof who);
		if (!who[0])
			return;
		if (IS("wii"))
			sprintf(line, "/quote WHOIS %s %s", who, who);
		else
			sprintf(line, "/quote %s %s", IS2("ww", "whowas") ? "WHOWAS" : "WHOIS", who);
		send_irc(line);
	} else if (IS("ver")) {
		sprintf(line, "/ctcp %.60s VERSION", *rest ? rest : b->name);
		send_irc(line);
	} else if (IS("invite") && *rest && !strchr(rest, ' ')) {
		if ((c = chan_or_say()) == NULL)
			return;
		sprintf(line, "/quote INVITE %.60s %s", rest, c);
		send_irc(line);
	} else if (IS("back")) {
		send_irc("/away");
	} else if (IS("sv")) {
		if (b->type == B_STATUS)
			return;
		sprintf(line, "xirc " VERSION " (ircII in a Motif window) on Atari System V, 68030");
		privmsg(b->name, line, 0);
		echo_said(cur, b->name, line, 0);
	} else if (IS("url")) {
		if (nurl == 0)
			note(cur, "No addresses seen yet.");
		for (i = nurl > NURL ? nurl - NURL : 0; i < nurl; i++) {
			sprintf(line, C_TEAL "[" C_WHITE "url" C_TEAL "]" C_OFF " " "\037%.200s", urls[i % NURL]);
			addline(cur, line);
		}
	} else if (IS("set") && strncmp(rest, "rejoin", 6) == 0) {
		if (strstr(rest, "on"))
			cf_rejoin = 1;
		else if (strstr(rest, "off"))
			cf_rejoin = 0;
		sprintf(line, "Rejoining a channel after a kick is %s.", cf_rejoin ? "on" : "off");
		note(cur, line);
		save_rc();
	} else if (IS2("bhelp", "about")) {
		if (IS("about"))
			banner(cur);
		for (i = 0; help_text[i]; i++)
			addline(cur, help_text[i]);
	} else if (IS("clear")) {
		if (sel_buf == cur)
			sel_on = 0;
		clearbuf(b);
		view_changed();
	} else if (IS2("quit", "exit")) {
		if (child > 0) {
			send_irc(s);
			if (to_irc >= 0) {
				close(to_irc);
				to_irc = -1;
			}
		}
	} else
		send_irc(s);		/* /nick, /away, /list, /ignore, /dcc ... */
#undef IS
#undef IS2
}

static void
input_activate(Widget w, XtPointer cd, XtPointer d)
{
	char *s = XmTextFieldGetString(inputw);

	XmTextFieldSetString(inputw, "");
	typed(s);
	XtFree(s);
}

/* Up and Down: the lines typed before */
static void
hist_action(Widget w, XEvent *e, String *p, Cardinal *n)
{
	if (*n < 1 || nhist == 0)
		return;
	if (p[0][0] == 'p' && hpos > 0)
		hpos--;
	else if (p[0][0] == 'n' && hpos < nhist)
		hpos++;
	XmTextFieldSetString(inputw, hpos < nhist ? hist[hpos] : "");
	XmTextFieldSetInsertionPosition(inputw, XmTextFieldGetLastPosition(inputw));
}

/* Tab: the nick being typed, from the channel's, the next one at each
 * press; on an empty line (or one Tab made) "/msg NICK " for who wrote
 * to us, the one before at each press */
static void
complete_action(Widget w, XEvent *e, String *p, Cardinal *n)
{
	static char stem[NICKLEN];
	static int last = -1, last_start = -1, last_end = -1;
	static char made[NICKLEN + 8];
	char *s = XmTextFieldGetString(inputw);
	XmTextPosition pos = XmTextFieldGetInsertionPosition(inputw);
	Buf *b = bufs[cur];
	int start = pos, i, len;
	char out[NICKLEN + 8];

	if (*s == '\0' || (made[0] && strcmp(s, made) == 0)) {
		if (nmsgtab > 0) {
			if (*s)
				msgtab_at = (msgtab_at + 1) % nmsgtab;
			sprintf(made, "/msg %s ", msgtab[msgtab_at]);
			XmTextFieldSetString(inputw, made);
			XmTextFieldSetInsertionPosition(inputw, strlen(made));
		}
		XtFree(s);
		return;
	}
	made[0] = '\0';
	if (b->type != B_CHANNEL) {
		XtFree(s);
		return;
	}
	/* the same place as the last Tab left: the next nick for that stem */
	if (last >= 0 && (int)pos == last_end && last_start <= (int)pos)
		start = last_start;
	else {
		while (start > 0 && s[start - 1] != ' ')
			start--;
		len = pos - start;
		if (len <= 0 || len >= NICKLEN) {
			XtFree(s);
			return;
		}
		memcpy(stem, s + start, len);
		stem[len] = '\0';
		last = -1;
	}
	len = strlen(stem);
	for (i = 1; i <= b->nnick; i++) {
		int k = (last + i) % b->nnick;

		if (b->nnick > 0 && ncase(b->nicks[k].nick, stem, len) && (int)strlen(b->nicks[k].nick) >= len) {
			sprintf(out, "%s%s", b->nicks[k].nick, start == 0 ? ": " : " ");
			XmTextFieldReplace(inputw, start, pos, out);
			XmTextFieldSetInsertionPosition(inputw, start + strlen(out));
			last = k;
			last_start = start;
			last_end = start + strlen(out);
			XtFree(s);
			return;
		}
	}
	last = -1;
	XtFree(s);
}

/* PgUp and PgDn */
static void
scroll_action(Widget w, XEvent *e, String *p, Cardinal *n)
{
	if (*n < 1)
		return;
	view_scroll(p[0][0] == 'u' ? -(vrows - 1) : vrows - 1);
}

/* Alt+1 .. Alt+9: that buffer; Alt+0: the status window */
static void
buffer_action(Widget w, XEvent *e, String *p, Cardinal *n)
{
	int k;

	if (*n < 1)
		return;
	k = atoi(p[0]);
	if (k >= 0 && k < nbuf)
		show(k);
}

/* --- the window -------------------------------------------------------- */

static void
show(int b)
{
	Buf *bb;
	char t[100];

	if (b < 0 || b >= nbuf)
		b = 0;
	bb = bufs[b];
	cur = b;
	bb->follow = 1;
	XmTextFieldSetString(topicw, bb->topic);
	if (bb->unread || bb->mention) {
		bb->unread = bb->mention = 0;
	}
	relabel(b);
	XmListSelectPos(buflist, b + 1, False);
	shownicks();
	sprintf(t, " %.60s ", bb->type == B_STATUS ? "(status)" : bb->name);
	{
		XmString x = XmStringCreateSimple(t);

		XtVaSetValues(targetw, XmNlabelString, x, NULL);
		XmStringFree(x);
	}
	view_changed();
	stat_draw();
	XmProcessTraversal(inputw, XmTRAVERSE_CURRENT);
}

static void
buflist_pick(Widget w, XtPointer cd, XtPointer d)
{
	XmListCallbackStruct *l = (XmListCallbackStruct *)d;

	show(l->item_position - 1);
}

static void
nick_pick(Widget w, XtPointer cd, XtPointer d)
{
	XmListCallbackStruct *l = (XmListCallbackStruct *)d;
	char *s;

	if (!XmStringGetLtoR(l->item, XmSTRING_DEFAULT_CHARSET, &s))
		return;
	show(newbuf(B_CHAT, s + 1));		/* (after the @ / + column) */
	XtFree(s);
}

/* --- settings: ~/.xircrc ----------------------------------------------- */

static void
rcpath(char *p)
{
	const char *h = getenv("HOME");

	sprintf(p, "%.200s/.xircrc", h && strcmp(h, "/") ? h : "");
}

static void
load_rc(void)
{
	char p[256], l[300], *v;
	FILE *f;

	rcpath(p);
	if ((f = fopen(p, "r")) == NULL)
		return;
	while (fgets(l, sizeof l, f)) {
		if ((v = strchr(l, '\n')) != NULL)
			*v = '\0';
		if ((v = strchr(l, '=')) == NULL)
			continue;
		*v++ = '\0';
		if (strcmp(l, "nick") == 0) put(cf_nick, v, sizeof cf_nick);
		else if (strcmp(l, "server") == 0) put(cf_server, v, sizeof cf_server);
		else if (strcmp(l, "port") == 0) cf_port = atoi(v);
		else if (strcmp(l, "tls") == 0) cf_tls = atoi(v);
		else if (strcmp(l, "name") == 0) put(cf_name, v, sizeof cf_name);
		else if (strcmp(l, "channels") == 0) put(cf_chans, v, sizeof cf_chans);
		else if (strcmp(l, "rejoin") == 0) cf_rejoin = atoi(v);
	}
	fclose(f);
}

static void
save_rc(void)
{
	char p[256];
	FILE *f;

	rcpath(p);
	if ((f = fopen(p, "w")) == NULL)
		return;
	fprintf(f, "nick=%s\nserver=%s\nport=%d\ntls=%d\nname=%s\nchannels=%s\nrejoin=%d\n",
	    cf_nick, cf_server, cf_port, cf_tls, cf_name, cf_chans, cf_rejoin);
	fclose(f);
}

/* --- dialogs and menus ------------------------------------------------- */

static void
dlg_ok(Widget w, XtPointer cd, XtPointer d)
{
	char *s;

	s = XmTextFieldGetString(dlg_nick); put(cf_nick, s, sizeof cf_nick); XtFree(s);
	s = XmTextFieldGetString(dlg_server); put(cf_server, s, sizeof cf_server); XtFree(s);
	s = XmTextFieldGetString(dlg_port); cf_port = atoi(s); XtFree(s);
	s = XmTextFieldGetString(dlg_name); put(cf_name, s, sizeof cf_name); XtFree(s);
	s = XmTextFieldGetString(dlg_chans); put(cf_chans, s, sizeof cf_chans); XtFree(s);
	cf_tls = XmToggleButtonGetState(dlg_tls);
	if (cf_port <= 0)
		cf_port = cf_tls ? 6697 : 6667;
	XtUnmanageChild(connect_dlg);
	save_rc();
	connect_irc();
}

static void
dlg_cancel(Widget w, XtPointer cd, XtPointer d)
{
	XtUnmanageChild(connect_dlg);
}

static void
tls_toggled(Widget w, XtPointer cd, XtPointer d)
{
	char *s = XmTextFieldGetString(dlg_port);
	int on = XmToggleButtonGetState(dlg_tls);

	/* the usual ports follow the switch */
	if (strcmp(s, "6697") == 0 && !on)
		XmTextFieldSetString(dlg_port, "6667");
	else if (strcmp(s, "6667") == 0 && on)
		XmTextFieldSetString(dlg_port, "6697");
	XtFree(s);
}

/* a label and a field, one row of the connect dialog under `above' */
static Widget
row(Widget form, Widget above, const char *label, const char *name, int cols)
{
	Widget l, f;
	Arg a[NARG];
	int n;

	n = 0;
	XtSetArg(a[n], XmNtopAttachment, above ? XmATTACH_WIDGET : XmATTACH_FORM); n++;
	if (above) { XtSetArg(a[n], XmNtopWidget, above); n++; }
	XtSetArg(a[n], XmNtopOffset, 6); n++;
	XtSetArg(a[n], XmNleftAttachment, XmATTACH_POSITION); n++;
	XtSetArg(a[n], XmNleftPosition, 35); n++;
	XtSetArg(a[n], XmNrightAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNrightOffset, 8); n++;
	XtSetArg(a[n], XmNcolumns, cols); n++;
	f = XmCreateTextField(form, (char *)name, a, n);
	XtManageChild(f);
	n = 0;
	XtSetArg(a[n], XmNtopAttachment, XmATTACH_OPPOSITE_WIDGET); n++;
	XtSetArg(a[n], XmNtopWidget, f); n++;
	XtSetArg(a[n], XmNbottomAttachment, XmATTACH_OPPOSITE_WIDGET); n++;
	XtSetArg(a[n], XmNbottomWidget, f); n++;
	XtSetArg(a[n], XmNleftAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNleftOffset, 8); n++;
	XtSetArg(a[n], XmNrightAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNrightWidget, f); n++;
	XtSetArg(a[n], XmNalignment, XmALIGNMENT_END); n++;
	XtSetArg(a[n], XmNlabelString, XmStringCreateSimple((char *)label)); n++;
	l = XmCreateLabel(form, "label", a, n);
	XtManageChild(l);
	return f;
}

static void
make_connect_dialog(void)
{
	Widget form, ok, cancel, sep;
	Arg a[NARG];
	int n;

	n = 0;
	XtSetArg(a[n], XmNdialogTitle, XmStringCreateSimple("Connect")); n++;
	XtSetArg(a[n], XmNautoUnmanage, False); n++;
	XtSetArg(a[n], XmNfractionBase, 100); n++;
	connect_dlg = form = XmCreateFormDialog(top, "connect", a, n);
	dlg_nick = row(form, NULL, "Nickname:", "nick", 16);
	dlg_server = row(form, dlg_nick, "Server:", "server", 26);
	dlg_port = row(form, dlg_server, "Port:", "port", 6);
	n = 0;
	XtSetArg(a[n], XmNtopAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNtopWidget, dlg_port); n++;
	XtSetArg(a[n], XmNtopOffset, 4); n++;
	XtSetArg(a[n], XmNleftAttachment, XmATTACH_POSITION); n++;
	XtSetArg(a[n], XmNleftPosition, 35); n++;
	XtSetArg(a[n], XmNlabelString, XmStringCreateSimple("TLS (encrypted)")); n++;
	dlg_tls = XmCreateToggleButton(form, "tls", a, n);
	XtAddCallback(dlg_tls, XmNvalueChangedCallback, tls_toggled, NULL);
	XtManageChild(dlg_tls);
	dlg_name = row(form, dlg_tls, "Real name:", "name", 26);
	dlg_chans = row(form, dlg_name, "Join channels:", "channels", 26);
	n = 0;
	XtSetArg(a[n], XmNtopAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNtopWidget, dlg_chans); n++;
	XtSetArg(a[n], XmNtopOffset, 10); n++;
	XtSetArg(a[n], XmNleftAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNrightAttachment, XmATTACH_FORM); n++;
	sep = XmCreateSeparator(form, "sep", a, n);
	XtManageChild(sep);
	n = 0;
	XtSetArg(a[n], XmNtopAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNtopWidget, sep); n++;
	XtSetArg(a[n], XmNtopOffset, 8); n++;
	XtSetArg(a[n], XmNbottomAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNbottomOffset, 8); n++;
	XtSetArg(a[n], XmNleftAttachment, XmATTACH_POSITION); n++;
	XtSetArg(a[n], XmNleftPosition, 15); n++;
	XtSetArg(a[n], XmNrightAttachment, XmATTACH_POSITION); n++;
	XtSetArg(a[n], XmNrightPosition, 45); n++;
	XtSetArg(a[n], XmNlabelString, XmStringCreateSimple("Connect")); n++;
	ok = XmCreatePushButton(form, "ok", a, n);
	XtAddCallback(ok, XmNactivateCallback, dlg_ok, NULL);
	XtManageChild(ok);
	n = 0;
	XtSetArg(a[n], XmNtopAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNtopWidget, sep); n++;
	XtSetArg(a[n], XmNtopOffset, 8); n++;
	XtSetArg(a[n], XmNbottomAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNbottomOffset, 8); n++;
	XtSetArg(a[n], XmNleftAttachment, XmATTACH_POSITION); n++;
	XtSetArg(a[n], XmNleftPosition, 55); n++;
	XtSetArg(a[n], XmNrightAttachment, XmATTACH_POSITION); n++;
	XtSetArg(a[n], XmNrightPosition, 85); n++;
	XtSetArg(a[n], XmNlabelString, XmStringCreateSimple("Cancel")); n++;
	cancel = XmCreatePushButton(form, "cancel", a, n);
	XtAddCallback(cancel, XmNactivateCallback, dlg_cancel, NULL);
	XtManageChild(cancel);
	XtVaSetValues(form, XmNdefaultButton, ok, XmNcancelButton, cancel, NULL);
	XtAddCallback(dlg_nick, XmNactivateCallback, dlg_ok, NULL);
}

static void
open_connect(void)
{
	char port[12];

	XmTextFieldSetString(dlg_nick, cf_nick);
	XmTextFieldSetString(dlg_server, cf_server);
	sprintf(port, "%d", cf_port);
	XmTextFieldSetString(dlg_port, port);
	XmTextFieldSetString(dlg_name, cf_name);
	XmTextFieldSetString(dlg_chans, cf_chans);
	XmToggleButtonSetState(dlg_tls, cf_tls, False);
	XtManageChild(connect_dlg);
	XmProcessTraversal(dlg_nick, XmTRAVERSE_CURRENT);
}

static void
join_ok(Widget w, XtPointer cd, XtPointer d)
{
	XmSelectionBoxCallbackStruct *s = (XmSelectionBoxCallbackStruct *)d;
	char *ch, line[200];

	if (!XmStringGetLtoR(s->value, XmSTRING_DEFAULT_CHARSET, &ch))
		return;
	if (*ch) {
		sprintf(line, "/join %s%.150s", ischan(ch) ? "" : "#", ch);
		send_irc(line);
	}
	XtFree(ch);
}

static void
quit_now(void)
{
	disconnect_irc();
	if (script_path[0])
		unlink(script_path);
	exit(0);
}

static void
menu_cb(Widget w, XtPointer cd, XtPointer d)
{
	switch ((long)cd) {
	case 1: open_connect(); break;
	case 2: disconnect_irc(); break;
	case 3: quit_now(); break;
	case 4:
		if (!join_dlg) {
			Arg a[NARG];
			int n = 0;

			XtSetArg(a[n], XmNselectionLabelString, XmStringCreateSimple("Channel to join:")); n++;
			XtSetArg(a[n], XmNdialogTitle, XmStringCreateSimple("Join")); n++;
			join_dlg = XmCreatePromptDialog(top, "join", a, n);
			XtAddCallback(join_dlg, XmNokCallback, join_ok, NULL);
			XtUnmanageChild(XmSelectionBoxGetChild(join_dlg, XmDIALOG_HELP_BUTTON));
		}
		XtManageChild(join_dlg);
		break;
	case 5: typed("/part"); break;
	case 6: typed("/close"); break;
	case 7: {
		Widget m;
		Arg a[NARG];
		int n = 0;

		XtSetArg(a[n], XmNmessageString, XmStringCreateLtoR(
		    "xirc " VERSION ": ircII in a Motif window, in colour.\n\n"
		    "Type text to talk in the channel or chat on screen;\n"
		    "/j #channel, /m nick text, /me does something,\n"
		    "/l, /close, /t topic, /wi nick, /nick newnick, /quit.\n"
		    "/bhelp lists the rest; other commands go to ircII\n"
		    "as typed (/help).\n\n"
		    "Tab finishes a nick, and on an empty line starts a\n"
		    "/msg to who wrote last. Up and Down bring back lines,\n"
		    "Shift+Up and Shift+Down (or PgUp, PgDn) scroll,\n"
		    "Alt+1..9 pick a buffer.\n"
		    "Drag over text to copy it; double-click a nick for\n"
		    "a private chat.",
		    XmSTRING_DEFAULT_CHARSET)); n++;
		XtSetArg(a[n], XmNdialogTitle, XmStringCreateSimple("About xirc")); n++;
		m = XmCreateMessageDialog(top, "about", a, n);
		XtUnmanageChild(XmMessageBoxGetChild(m, XmDIALOG_CANCEL_BUTTON));
		XtUnmanageChild(XmMessageBoxGetChild(m, XmDIALOG_HELP_BUTTON));
		XtManageChild(m);
		break;
	}
	}
}

static void
menu(Widget bar, const char *title, char mn, const char **items, int first)
{
	Widget pd, cb, b;
	Arg a[NARG];
	int n, i;

	pd = XmCreatePulldownMenu(bar, "pulldown", NULL, 0);
	n = 0;
	XtSetArg(a[n], XmNsubMenuId, pd); n++;
	XtSetArg(a[n], XmNlabelString, XmStringCreateSimple((char *)title)); n++;
	XtSetArg(a[n], XmNmnemonic, mn); n++;
	cb = XmCreateCascadeButton(bar, (char *)title, a, n);
	XtManageChild(cb);
	if (strcmp(title, "Help") == 0)
		XtVaSetValues(bar, XmNmenuHelpWidget, cb, NULL);
	for (i = 0; items[i]; i++) {
		n = 0;
		XtSetArg(a[n], XmNlabelString, XmStringCreateSimple((char *)items[i])); n++;
		b = XmCreatePushButton(pd, "item", a, n);
		XtAddCallback(b, XmNactivateCallback, menu_cb, (XtPointer)(long)(first + i));
		XtManageChild(b);
	}
}

static void
wm_close(Widget w, XtPointer cd, XtPointer d)
{
	quit_now();
}

static void
on_signal(int s)
{
	if (script_path[0])
		unlink(script_path);
	if (child > 0)
		kill(child, SIGTERM);
	_exit(1);
}

static String fallback[] = {
	/* the session's grey (as Mwm.colour), not Motif 1.1's own blue; 1.1
	 * does not work shadows out from the background, so they are given */
	"XIrc*background: #b4bccc",
	"XIrc*foreground: black",
	"XIrc*topShadowColor: #e4e8f0",
	"XIrc*bottomShadowColor: #646c80",
	"XIrc*armColor: #9aa2b4",
	"XIrc*selectColor: #4a6a94",
	"XIrc*troughColor: #9aa2b4",
	"XIrc*highlightColor: black",
	"XIrc*XmTextField.background: black",
	"XIrc*XmTextField.foreground: #e0e0e0",
	"XIrc*XmList.background: black",
	"XIrc*XmList.foreground: #c8c8c8",
	"XIrc*topic.background: #3a3aca",
	"XIrc*topic.foreground: white",
	"XIrc*view.background: black",
	"XIrc*status.background: #3a3aca",
	"XIrc*input.fontList: fixed",
	"XIrc*buffers.fontList: fixed",
	"XIrc*nicks.fontList: fixed",
	"XIrc*topic.fontList: fixed",
	"XIrc*buffers.visibleItemCount: 16",
	NULL
};

static XtActionsRec actions[] = {
	{ "xirc-history", hist_action },
	{ "xirc-complete", complete_action },
	{ "xirc-scroll", scroll_action },
	{ "xirc-buffer", buffer_action },
};

int
main(int argc, char **argv)
{
	Widget mainw, bar, form, label;
	Arg a[NARG];
	int n, i;
	Atom del;
	static const char *srv_items[] = { "Connect...", "Disconnect", "Quit", NULL };
	static const char *chan_items[] = { "Join...", "Leave", "Close", NULL };
	static const char *help_items[] = { "About xirc", NULL };

	top = XtAppInitialize(&app, "XIrc", NULL, 0, &argc, argv, fallback, NULL, 0);
	XtAppAddActions(app, actions, XtNumber(actions));
	view_init();

	signal(SIGPIPE, SIG_IGN);
	/* (not over nohup's or a background shell's "ignore") */
	if (signal(SIGINT, on_signal) == SIG_IGN)
		signal(SIGINT, SIG_IGN);
	signal(SIGTERM, on_signal);
	if (signal(SIGHUP, on_signal) == SIG_IGN)
		signal(SIGHUP, SIG_IGN);
	load_rc();
	if (getenv("XIRC_IRC"))
		put(ircprog, getenv("XIRC_IRC"), sizeof ircprog);
	else if (access("/opt/ircii/bin/irc", X_OK) == 0)	/* the patcher's */
		strcpy(ircprog, "/opt/ircii/bin/irc");
	/* xirc [nick [server[:port]]] [-notls] */
	for (i = 1; i < argc; i++) {
		if (strcmp(argv[i], "-notls") == 0 || strcmp(argv[i], "-nossl") == 0) {
			cf_tls = 0;
			if (cf_port == 6697)
				cf_port = 6667;
		} else if (!cf_nick[0] || i == 1)
			put(cf_nick, argv[i], sizeof cf_nick);
		else {
			char *c = strchr(argv[i], ':');

			if (c) {
				*c++ = '\0';
				cf_port = atoi(c);
			}
			put(cf_server, argv[i], sizeof cf_server);
		}
	}

	mainw = XmCreateMainWindow(top, "main", NULL, 0);
	XtManageChild(mainw);
	bar = XmCreateMenuBar(mainw, "menubar", NULL, 0);
	menu(bar, "Server", 'S', srv_items, 1);
	menu(bar, "Channel", 'C', chan_items, 4);
	menu(bar, "Help", 'H', help_items, 7);
	XtManageChild(bar);

	form = XmCreateForm(mainw, "form", NULL, 0);

	/* the bottom row: where text goes, and the line typed */
	n = 0;
	XtSetArg(a[n], XmNbottomAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNbottomOffset, 10); n++;
	XtSetArg(a[n], XmNleftAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNleftOffset, 4); n++;
	XtSetArg(a[n], XmNlabelString, XmStringCreateSimple(" (status) ")); n++;
	targetw = label = XmCreateLabel(form, "target", a, n);
	XtManageChild(label);
	n = 0;
	XtSetArg(a[n], XmNbottomAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNbottomOffset, 4); n++;
	XtSetArg(a[n], XmNleftAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNleftWidget, label); n++;
	XtSetArg(a[n], XmNrightAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNrightOffset, 4); n++;
	inputw = XmCreateTextField(form, "input", a, n);
	XtAddCallback(inputw, XmNactivateCallback, input_activate, NULL);
	XtOverrideTranslations(inputw, XtParseTranslationTable(
	    "<Key>Up: xirc-history(prev)\n"
	    "<Key>Down: xirc-history(next)\n"
	    "<Key>Tab: xirc-complete()\n"
	    "Shift<Key>Up: xirc-scroll(up)\n"
	    "Shift<Key>Down: xirc-scroll(down)\n"
	    "<Key>Prior: xirc-scroll(up)\n"
	    "<Key>Next: xirc-scroll(down)\n"
	    "Mod1<Key>0: xirc-buffer(0)\n"
	    "Mod1<Key>1: xirc-buffer(1)\n"
	    "Mod1<Key>2: xirc-buffer(2)\n"
	    "Mod1<Key>3: xirc-buffer(3)\n"
	    "Mod1<Key>4: xirc-buffer(4)\n"
	    "Mod1<Key>5: xirc-buffer(5)\n"
	    "Mod1<Key>6: xirc-buffer(6)\n"
	    "Mod1<Key>7: xirc-buffer(7)\n"
	    "Mod1<Key>8: xirc-buffer(8)\n"
	    "Mod1<Key>9: xirc-buffer(9)"));
	/* Motif's own names for the same keys, where it has them (a table
	 * of its own: a name this Motif does not know spoils only this one) */
	XtOverrideTranslations(inputw, XtParseTranslationTable(
	    "Shift<Key>osfUp: xirc-scroll(up)\n"
	    "Shift<Key>osfDown: xirc-scroll(down)\n"
	    "<Key>osfUp: xirc-history(prev)\n"
	    "<Key>osfDown: xirc-history(next)\n"
	    "<Key>osfPageUp: xirc-scroll(up)\n"
	    "<Key>osfPageDown: xirc-scroll(down)"));
	XtManageChild(inputw);
	/* (the label is not tied to the field's top as well: Motif 1.1's Form
	 * calls a pair that refer to each other circular, and loops) */

	/* the channels and chats, on the left */
	n = 0;
	XtSetArg(a[n], XmNtopAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNtopOffset, 4); n++;
	XtSetArg(a[n], XmNleftAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNleftOffset, 4); n++;
	XtSetArg(a[n], XmNbottomAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNbottomWidget, inputw); n++;
	XtSetArg(a[n], XmNbottomOffset, 4); n++;
	XtSetArg(a[n], XmNselectionPolicy, XmBROWSE_SELECT); n++;
	XtSetArg(a[n], XmNscrollBarDisplayPolicy, XmAS_NEEDED); n++;
	XtSetArg(a[n], XmNlistSizePolicy, XmCONSTANT); n++;
	XtSetArg(a[n], XmNwidth, 130); n++;
	buflist = XmCreateScrolledList(form, "buffers", a, n);
	XtAddCallback(buflist, XmNbrowseSelectionCallback, buflist_pick, NULL);
	XtManageChild(buflist);

	/* the nicks of the channel on screen, on the right */
	n = 0;
	XtSetArg(a[n], XmNtopAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNtopOffset, 4); n++;
	XtSetArg(a[n], XmNrightAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNrightOffset, 4); n++;
	XtSetArg(a[n], XmNbottomAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNbottomWidget, inputw); n++;
	XtSetArg(a[n], XmNbottomOffset, 4); n++;
	XtSetArg(a[n], XmNselectionPolicy, XmBROWSE_SELECT); n++;
	XtSetArg(a[n], XmNscrollBarDisplayPolicy, XmAS_NEEDED); n++;
	XtSetArg(a[n], XmNlistSizePolicy, XmCONSTANT); n++;
	XtSetArg(a[n], XmNwidth, 120); n++;
	nicklist = XmCreateScrolledList(form, "nicks", a, n);
	XtAddCallback(nicklist, XmNdefaultActionCallback, nick_pick, NULL);
	XtManageChild(nicklist);

	/* the topic, then the text, between them */
	n = 0;
	XtSetArg(a[n], XmNtopAttachment, XmATTACH_FORM); n++;
	XtSetArg(a[n], XmNtopOffset, 4); n++;
	XtSetArg(a[n], XmNleftAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNleftWidget, XtParent(buflist)); n++;
	XtSetArg(a[n], XmNleftOffset, 4); n++;
	XtSetArg(a[n], XmNrightAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNrightWidget, XtParent(nicklist)); n++;
	XtSetArg(a[n], XmNrightOffset, 4); n++;
	XtSetArg(a[n], XmNeditable, False); n++;
	XtSetArg(a[n], XmNcursorPositionVisible, False); n++;
	XtSetArg(a[n], XmNtraversalOn, False); n++;
	topicw = XmCreateTextField(form, "topic", a, n);
	XtManageChild(topicw);
	/* the status bar, above the line typed */
	n = 0;
	XtSetArg(a[n], XmNleftAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNleftWidget, XtParent(buflist)); n++;
	XtSetArg(a[n], XmNleftOffset, 4); n++;
	XtSetArg(a[n], XmNrightAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNrightWidget, XtParent(nicklist)); n++;
	XtSetArg(a[n], XmNrightOffset, 4); n++;
	XtSetArg(a[n], XmNbottomAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNbottomWidget, inputw); n++;
	XtSetArg(a[n], XmNbottomOffset, 4); n++;
	XtSetArg(a[n], XmNheight, lh + 2); n++;
	XtSetArg(a[n], XmNtraversalOn, False); n++;
	statda = XmCreateDrawingArea(form, "status", a, n);
	XtAddCallback(statda, XmNexposeCallback, stat_expose, NULL);
	XtManageChild(statda);
	/* the text between the topic and the status bar, its scroll bar
	 * on the right */
	n = 0;
	XtSetArg(a[n], XmNtopAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNtopWidget, topicw); n++;
	XtSetArg(a[n], XmNtopOffset, 4); n++;
	XtSetArg(a[n], XmNrightAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNrightWidget, XtParent(nicklist)); n++;
	XtSetArg(a[n], XmNrightOffset, 4); n++;
	XtSetArg(a[n], XmNbottomAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNbottomWidget, statda); n++;
	XtSetArg(a[n], XmNorientation, XmVERTICAL); n++;
	XtSetArg(a[n], XmNmaximum, 24); n++;
	XtSetArg(a[n], XmNsliderSize, 24); n++;
	XtSetArg(a[n], XmNtraversalOn, False); n++;
	viewsb = XmCreateScrollBar(form, "scroll", a, n);
	XtAddCallback(viewsb, XmNvalueChangedCallback, view_scrolled, NULL);
	XtAddCallback(viewsb, XmNdragCallback, view_scrolled, NULL);
	XtManageChild(viewsb);
	n = 0;
	XtSetArg(a[n], XmNtopAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNtopWidget, topicw); n++;
	XtSetArg(a[n], XmNtopOffset, 4); n++;
	XtSetArg(a[n], XmNleftAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNleftWidget, XtParent(buflist)); n++;
	XtSetArg(a[n], XmNleftOffset, 4); n++;
	XtSetArg(a[n], XmNrightAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNrightWidget, viewsb); n++;
	XtSetArg(a[n], XmNbottomAttachment, XmATTACH_WIDGET); n++;
	XtSetArg(a[n], XmNbottomWidget, statda); n++;
	XtSetArg(a[n], XmNwidth, 72 * cw + 4); n++;
	XtSetArg(a[n], XmNheight, 24 * lh); n++;
	XtSetArg(a[n], XmNtraversalOn, False); n++;
	viewda = XmCreateDrawingArea(form, "view", a, n);
	XtAddCallback(viewda, XmNexposeCallback, view_expose, NULL);
	XtAddCallback(viewda, XmNresizeCallback, view_resize_cb, NULL);
	XtAddCallback(viewda, XmNinputCallback, view_input, NULL);
	XtAddEventHandler(viewda, Button1MotionMask, False, view_motion, NULL);
	XtManageChild(viewda);
	XtManageChild(form);
	XmMainWindowSetAreas(mainw, bar, NULL, NULL, NULL, form);

	make_connect_dialog();
	newbuf(B_STATUS, "Status");
	cur = 0;
	banner(0);
	note(0, "Server, Connect... to start.");

	XtVaSetValues(top, XmNtitle, "xirc (not connected)", XmNiconName, "xirc",
	    XmNdeleteResponse, XmDO_NOTHING, NULL);
	del = XmInternAtom(XtDisplay(top), "WM_DELETE_WINDOW", False);
	XmAddWMProtocolCallback(top, del, wm_close, NULL);
	XtRealizeWidget(top);
	fcntl(ConnectionNumber(XtDisplay(top)), F_SETFD, 1);	/* not for irc */
	view_resized();
	show(0);
	XtAppAddTimeOut(app, 20000, stat_timer, NULL);
	if (cf_nick[0] && argc > 1)
		connect_irc();
	else
		open_connect();
	XtAppMainLoop(app);
	return 0;
}
