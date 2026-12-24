/* gemaes.c - tosgem's AES: objects, events, menus, forms, windows. The look
 * of objects and the way fields are edited follow EmuTOS's (GPL 2 or later).
 * Included by gem.c. */

/* ---- objects ----------------------------------------------------------------- */

#define OB(t, i)	((unsigned char *)(t) + 24L * (i))
#define NEXT(o)		W(o)
#define HEAD(o)		W((o) + 2)
#define TAIL(o)		W((o) + 4)
#define TYPE(o)		(W((o) + 6) & 0xff)
#define FLAGS(o)	W((o) + 8)
#define STATE(o)	W((o) + 10)
#define OX(o)		W((o) + 16)
#define OY(o)		W((o) + 18)
#define OW(o)		W((o) + 20)
#define OH(o)		W((o) + 22)

enum { G_BOX = 20, G_TEXT, G_BOXTEXT, G_IMAGE, G_USERDEF, G_IBOX, G_BUTTON, G_BOXCHAR, G_STRING,
	G_FTEXT, G_FBOXTEXT, G_ICON, G_TITLE };
enum { SELECTABLE = 1, DEFAULT = 2, EXIT = 4, EDITABLE = 8, RBUTTON = 16, LASTOB = 32,
	TOUCHEXIT = 64, HIDETREE = 128, INDIRECT = 256 };
enum { SELECTED = 1, CROSSED = 2, CHECKED = 4, DISABLED = 8, OUTLINED = 16, SHADOWED = 32 };

/* a TEDINFO */
#define T_TEXT(t)	((char *)L(t))
#define T_TMPL(t)	((char *)L((t) + 4))
#define T_VALID(t)	((char *)L((t) + 8))
#define T_FONT(t)	W((t) + 12)
#define T_JUST(t)	W((t) + 16)
#define T_COLOR(t)	(W((t) + 18) & 0xffff)
#define T_THICK(t)	W((t) + 22)
#define T_TXTLEN(t)	W((t) + 24)
#define T_TMPLEN(t)	W((t) + 26)

static long ob_spec(unsigned char *o)
{
	return FLAGS(o) & INDIRECT ? L(L(o + 12)) : L(o + 12);
}

static int ob_parent(unsigned char *t, int i)
{
	int p, n = 0;

	if (i == 0)
		return -1;
	for (p = NEXT(OB(t, i)); p >= 0 && TAIL(OB(t, p)) != i && n++ < 2000; p = NEXT(OB(t, i)))
		i = p;
	return p;
}

static void ob_xy(unsigned char *t, int i, int *x, int *y)
{
	*x = *y = 0;
	for (; i >= 0; i = ob_parent(t, i))
		*x += OX(OB(t, i)), *y += OY(OB(t, i));
}

/* the template with the text put in its _ places */
static void ob_format(unsigned char *ted, char *out)
{
	const char *t = T_TMPL(ted), *r = T_TEXT(ted);
	int tl = strlen(t), rl = *r == '@' ? 0 : strlen(r), i, k;

	out[tl] = 0;
	if (T_JUST(ted) == 1) {			/* right */
		for (i = tl - 1, k = rl - 1; i >= 0; i--)
			out[i] = t[i] != '_' ? t[i] : k >= 0 ? r[k--] : '_';
	} else
		for (i = k = 0; i < tl; i++)
			out[i] = t[i] != '_' ? t[i] : k < rl ? r[k++] : '_';
}

/* where ted text of n characters starts in x,y,w,h */
static void ob_just(int just, const struct font *f, int n, int *x, int *y, int w, int h)
{
	if (h > f->h)
		*y += (h - f->h + 1) / 2;
	w -= n * f->w;
	if (w > 0)
		*x += just == 2 ? (w + 1) / 2 : just == 1 ? w : 0;
}

/* the program's own code, called from inside a call of its: it may trap */
static long call_program(long f, long arg)
{
	sigset_t t, old;
	long v;

	sigemptyset(&t);
	sigaddset(&t, SIGTRAP);
	sigaddset(&t, SIGSYS);
	sigprocmask(SIG_UNBLOCK, &t, &old);
	v = ((long (*)(long)) f)(arg);
	sigprocmask(SIG_SETMASK, &old, (sigset_t *)0);
	return v;
}

/* thickness: more than 0 inside, less outside */
static void ob_border(int x, int y, int w, int h, int th, int c)
{
	if (th > 0)
		frame(x, y, w, h, th, c);
	else if (th < 0)
		frame(x + th, y + th, w - 2 * th, h - 2 * th, 1 - th, c);
}

static void ob_draw1(unsigned char *t, int i, int x, int y)
{
	unsigned char *o = OB(t, i);
	int type = TYPE(o), w = OW(o), h = OH(o), st = STATE(o), fl = FLAGS(o);
	int th = 0, bc = 1, tc = 1, ic = 0, ip = 0, mode = TRANS, in, n;
	long sp = ob_spec(o);
	unsigned char *ted = (unsigned char *)sp;
	char buf[512];

	if ((fl & HIDETREE) || sp == -1 || !D.s)
		return;
	if (x > D.x1 + 8 || y > D.y1 + 8 || x + w + 8 < D.x0 || y + h + 8 < D.y0)
		return;
	switch (type) {
	case G_BOX: case G_IBOX: case G_BOXCHAR:
		th = (signed char)(sp >> 16);
		in = sp & 0xffff;
		goto crack;
	case G_TEXT: case G_BOXTEXT: case G_FTEXT: case G_FBOXTEXT:
		th = T_THICK(ted);
		in = T_COLOR(ted);
	crack:
		bc = in >> 12 & 15; tc = in >> 8 & 15;
		mode = in & 0x80 ? REPLACE : TRANS;
		ip = in >> 4 & 7; ic = in & 15;
		break;
	case G_BUTTON:
		th = -1 - ((fl & EXIT) != 0) - ((fl & DEFAULT) != 0);
		break;
	}
	in = th > 0 ? th : 0;
	switch (type) {
	case G_BOX: case G_BOXCHAR: case G_BUTTON: case G_BOXTEXT: case G_FBOXTEXT: case G_IBOX:
		ob_border(x, y, w, h, th, bc);
		if (type != G_IBOX)
			fill(x + in, y + in, w - 2 * in, h - 2 * in, ip == 0 ? 0 : ip == 7 ? 1 : 2, ip, ic, REPLACE);
	}
	switch (type) {
	case G_BOXCHAR: {
		int cx = x + in, cy = y + in;

		buf[0] = sp >> 24;
		ob_just(2, SYSFONT, 1, &cx, &cy, w - 2 * in, h - 2 * in);
		if (buf[0])
			text_in(SYSFONT, cx, cy, buf, 1, mode, tc, 0, 0);
		break;
	}
	case G_TEXT: case G_BOXTEXT: case G_FTEXT: case G_FBOXTEXT: {
		const struct font *f = T_FONT(ted) == 5 ? &fonts[0] : SYSFONT;
		int cx = x + in, cy = y + in;

		if (type == G_FTEXT || type == G_FBOXTEXT) {
			if (strlen(T_TMPL(ted)) >= sizeof buf)
				break;
			ob_format(ted, buf);
		} else {
			strncpy(buf, T_TEXT(ted), sizeof buf - 1);
			buf[sizeof buf - 1] = 0;
		}
		n = strlen(buf);
		ob_just(T_JUST(ted), f, n, &cx, &cy, w - 2 * in, h - 2 * in);
		text_in(f, cx, cy, buf, n, mode, tc, 0, 0);
		break;
	}
	case G_IMAGE:			/* data, bytes a line, lines, from x, y, colour */
		bits(x, y, W(ted + 4) * 8, W(ted + 6), (unsigned char *)L(ted), W(ted + 4),
		    W(ted + 8), W(ted + 10), TRANS, W(ted + 12), 0);
		break;
	case G_ICON: {			/* mask, data, text, char, 10 words */
		int ch = W(ted + 12) & 0xffff, fg = ch >> 12, bg = ch >> 8 & 15, iw = W(ted + 22), ih = W(ted + 24);
		int ix = x + W(ted + 18), iy = y + W(ted + 20), tx = x + W(ted + 26), ty = y + W(ted + 28);
		int tw = W(ted + 30), tht = W(ted + 32);

		if (st & SELECTED)
			n = fg, fg = bg, bg = n;
		bits(ix, iy, iw, ih, (unsigned char *)L(ted), iw / 8, 0, 0, TRANS, bg, 0);
		n = strlen((char *)L(ted + 8));
		if (n)
			box(tx, ty, tw, tht, bg);
		bits(ix, iy, iw, ih, (unsigned char *)L(ted + 4), iw / 8, 0, 0, TRANS, fg, 0);
		buf[0] = ch & 0xff;
		if (buf[0])
			text_in(&fonts[0], ix + W(ted + 14), iy + W(ted + 16), buf, 1, TRANS, fg, 0, 0);
		ob_just(2, &fonts[0], n, &tx, &ty, tw, tht);
		text_in(&fonts[0], tx, ty, (char *)L(ted + 8), n, TRANS, fg, 0, 0);
		st &= ~SELECTED;
		break;
	}
	case G_USERDEF: {		/* the program draws it: code, parameter */
		static short pb[15];
		struct surf *s = D.s;
		int c[4];

		c[0] = D.x0; c[1] = D.y0; c[2] = D.x1 - D.x0; c[3] = D.y1 - D.y0;
		L(pb) = (long)t;
		pb[2] = i; pb[3] = pb[4] = st;
		pb[5] = x; pb[6] = y; pb[7] = w; pb[8] = h;
		pb[9] = c[0]; pb[10] = c[1]; pb[11] = c[2]; pb[12] = c[3];
		L(pb + 13) = L(sp + 4);
		st = call_program(L(sp), (long)pb);
		target(s, c[0], c[1], c[2], c[3]);
		break;
	}
	case G_STRING: case G_TITLE: case G_BUTTON:
		n = strlen((char *)sp);
		if (type == G_STRING && (st & DISABLED) && n > 3 && ((char *)sp)[0] == '-' && ((char *)sp)[1] == '-') {
			box(x, y + h / 2, w, 1, 1);	/* a menu's dividing line */
			break;
		}
		text(type == G_BUTTON ? x + (w - n * GW) / 2 : x, y + (h - GH) / 2, (char *)sp, n, 1);
		break;
	}
	if (st & OUTLINED) {
		frame(x - 3, y - 3, w + 6, h + 6, 1, 1);
		frame(x - 2, y - 2, w + 4, h + 4, 2, 0);
	}
	if (th > 0)
		x += th, y += th, w -= 2 * th, h -= 2 * th;
	else
		th = -th;
	if ((st & SHADOWED) && th) {
		box(x, y + h + th, w + th, 2 * th, bc);
		box(x + w + th, y, 2 * th, h + 3 * th, bc);
	}
	if (st & CHECKED)
		text(x + 2, y, "\010", 1, 1);
	if ((st & CROSSED) && damage(x, y, x + w, y + h)) {
		ink(REPLACE, 0);
		XDrawLine(dpy, D.s->pix, gc, x - D.s->x, y - D.s->y, x + w - 1 - D.s->x, y + h - 1 - D.s->y);
		XDrawLine(dpy, D.s->pix, gc, x - D.s->x, y + h - 1 - D.s->y, x + w - 1 - D.s->x, y - D.s->y);
	}
	if (st & DISABLED)
		fill(x, y, w, h, 2, 4, 0, TRANS);
	if (st & SELECTED)
		invert(x, y, w, h);
}

static void ob_draw(unsigned char *t, int i, int x, int y, int depth)
{
	int c, n = 0;

	x += OX(OB(t, i)); y += OY(OB(t, i));
	ob_draw1(t, i, x, y);
	if (depth <= 0 || (FLAGS(OB(t, i)) & HIDETREE))
		return;
	for (c = HEAD(OB(t, i)); c >= 0 && c != i && n++ < 2000; c = NEXT(OB(t, c)))
		ob_draw(t, c, x, y, depth - 1);
}

/* object i and what is in it, wherever it is */
static void ob_show(unsigned char *t, int i, int depth)
{
	int x, y;

	ob_xy(t, i, &x, &y);
	ob_draw(t, i, x - OX(OB(t, i)), y - OY(OB(t, i)), depth);
}

static int ob_find(unsigned char *t, int i, int depth, int px, int py)
{
	int x, y, c, f, last = -1, n = 0;
	unsigned char *o = OB(t, i);

	ob_xy(t, i, &x, &y);
	if ((FLAGS(o) & HIDETREE) || px < x || py < y || px >= x + OW(o) || py >= y + OH(o))
		return -1;
	if (depth > 0)
		for (c = HEAD(o); c >= 0 && c != i && n++ < 2000; c = NEXT(OB(t, c)))
			if ((f = ob_find(t, c, depth - 1, px, py)) >= 0)
				last = f;		/* the later one is on top */
	return last >= 0 ? last : i;
}

/* what a drawing call in x,y,w,h is for */
static struct surf *pick(int x, int y, int w, int h)
{
	struct surf *s;
	int cx = x + w / 2, cy = y + h / 2, i;

	for (s = surfs; s; s = s->next)
		if (s->kind == DIALOG && cx >= s->x && cx < s->x + s->w && cy >= s->y && cy < s->y + s->h)
			return s;
	for (i = 0; i < 2; i++) {
		int n = i ? top_win : draw_win;

		if (n > 0 && wins[n].open) {
			s = wins[n].s;
			if (x < s->x + s->w && x + w > s->x && y < s->y + s->h && y + h > s->y)
				return s;
		}
	}
	for (s = surfs; s; s = s->next)
		if (s->kind == GWIN && cx >= s->x && cx < s->x + s->w && cy >= s->y && cy < s->y + s->h)
			return s;
	return 0;
}

static void ob_change(unsigned char *t, int i, int state, int redraw)
{
	unsigned char *o = OB(t, i);
	int was = STATE(o), x, y, th, ty = TYPE(o);

	STATE(o) = state;
	if (!redraw || was == state || !D.s || (FLAGS(o) & HIDETREE))
		return;
	if ((was ^ state) == SELECTED && ty != G_ICON && ty != G_USERDEF) {
		ob_xy(t, i, &x, &y);
		th = ty == G_BOX || ty == G_IBOX || ty == G_BOXCHAR ? (signed char)(ob_spec(o) >> 16) :
		    ty == G_TEXT || ty == G_BOXTEXT || ty == G_FTEXT || ty == G_FBOXTEXT ?
		    T_THICK((unsigned char *)ob_spec(o)) : 0;
		if (th < 0)
			th = 0;
		invert(x + th, y + th, OW(o) - 2 * th, OH(o) - 2 * th);
	} else
		ob_show(t, i, 8);
}

/* ---- events -------------------------------------------------------------------- */

static short mq[32][8];			/* messages for the program */
static int mqn;
static unsigned short kq[64];		/* keys, scan code and character */
static int kqn;
static int mx, my, btn, kst, nclick;	/* the mouse, in GEM's coordinates */
static Time click_at;
static int click_x, click_y;
static struct { int code; struct gwin *g; long next; } held;	/* an arrow held down */
static unsigned char *menu;
static int wheel;			/* turned in a dialog: up -1, down 1 */

static long now_ms(void)
{
	struct timeval tv;

	gettimeofday(&tv);
	return (tv.tv_sec & 0x1fffff) * 1000 + tv.tv_usec / 1000;
}

static void msg(int type, int h, int a, int b, int c, int d)
{
	short *m;
	int i;

	if (type == 27)				/* only the last size counts */
		for (i = 0; i < mqn; i++)
			if (mq[i][0] == 27 && mq[i][3] == h) {
				mq[i][6] = c; mq[i][7] = d;
				return;
			}
	if (mqn == 32)
		return;
	m = mq[mqn++];
	m[0] = type; m[1] = 0; m[2] = 0; m[3] = h;
	m[4] = a; m[5] = b; m[6] = c; m[7] = d;
}

static void work_area(struct gwin *g, short *r)
{
	int k = g->kind, l = 1, t = HAS_TITLE(k) ? 19 : 1, rt = HAS_RIGHT(k) ? 19 : 1, b = HAS_BOTTOM(k) ? 19 : 1;

	if (k & INFO)
		t += 19;
	r[0] = g->cur[0] + l;
	r[1] = g->cur[1] + t;
	r[2] = g->cur[2] - l - rt;
	r[3] = g->cur[3] - t - b;
}

/* a slider: its track, then the slider in it, along x or y */
static void slider(struct gwin *g, int vert, int *p0, int *plen, int *s0, int *slen)
{
	short r[4];
	int k = g->kind, len, sz = vert ? g->vsize : g->hsize, pos = vert ? g->vpos : g->hpos;

	work_area(g, r);
	*p0 = vert ? r[1] - 1 : r[0] - 1;
	len = (vert ? r[3] : r[2]) + 2;
	if (vert ? k & UPARROW : k & LFARROW)
		*p0 += BAR, len -= BAR;
	if (vert ? k & DNARROW : k & RTARROW)
		len -= BAR;
	*plen = len;
	*slen = sz < 0 ? BAR : (long)len * sz / 1000;
	if (*slen < BAR)
		*slen = BAR;
	if (*slen > len)
		*slen = len;
	*s0 = *p0 + (long)(len - *slen) * pos / 1000;
}

static void gadget(int x, int y, int w, int h, int ch)
{
	char c = ch;

	box(x, y, w, h, 0);
	frame(x, y, w, h, 1, 1);
	if (ch)
		text(x + (w - GW) / 2, y + (h - GH) / 2, &c, 1, 1);
}

/* what we draw of a GEM window: info line, arrows, sliders */
static void draw_gadgets(struct gwin *g)
{
	short r[4];
	int k = g->kind, x, y, p, pl, s, sl;

	if (!g->open)
		return;
	whole(g->s);
	work_area(g, r);
	if (k & INFO) {
		box(g->cur[0], r[1] - 19, g->cur[2], 18, 0);
		box(g->cur[0], r[1] - 1, g->cur[2], 1, 1);
		text(g->cur[0] + 8, r[1] - 18, g->info, strlen(g->info), 1);
	}
	if (HAS_RIGHT(k)) {
		x = r[0] + r[2];
		box(x, r[1] - 1, 1, r[3] + 2, 1);
		box(x + 1, r[1], BAR, r[3], 0);
		if (k & UPARROW)
			gadget(x, r[1] - 1, BAR + 1, BAR + 1, 1);
		if (k & DNARROW)
			gadget(x, r[1] + r[3] - BAR, BAR + 1, BAR + 1, 2);
		if (k & VSLIDE) {
			slider(g, 1, &p, &pl, &s, &sl);
			fill(x + 1, p + 1, BAR - 1, pl - 1, 2, 4, 1, REPLACE);
			gadget(x, s, BAR + 1, sl + 1, 0);
		}
		if (HAS_BOTTOM(k))
			gadget(x, r[1] + r[3], BAR + 1, BAR + 1, k & SIZER ? 6 : 0);
	}
	if (HAS_BOTTOM(k)) {
		y = r[1] + r[3];
		box(r[0] - 1, y, r[2] + 2, 1, 1);
		if (k & LFARROW)
			gadget(r[0] - 1, y, BAR + 1, BAR + 1, 4);
		if (k & RTARROW)
			gadget(r[0] + r[2] - BAR, y, BAR + 1, BAR + 1, 3);
		if (k & HSLIDE) {
			slider(g, 0, &p, &pl, &s, &sl);
			fill(p + 1, y + 1, pl - 1, BAR - 1, 2, 4, 1, REPLACE);
			gadget(s, y, sl + 1, BAR + 1, 0);
		}
	}
}

static int next_event(long ms);

/* the button went down at mx,my in window g: 1 when it was on a gadget */
static int press_gadget(struct gwin *g)
{
	short r[4];
	int vert, p, pl, s, sl, at, k = g->kind, h = g - wins, code = -1, pos;

	work_area(g, r);
	if (mx >= r[0] && mx < r[0] + r[2] && my >= r[1] && my < r[1] + r[3])
		return 0;
	if (HAS_RIGHT(k) && mx >= r[0] + r[2] && my < r[1] + r[3])
		vert = 1;
	else if (HAS_BOTTOM(k) && my >= r[1] + r[3] && mx < r[0] + r[2])
		vert = 0;
	else
		return 1;
	slider(g, vert, &p, &pl, &s, &sl);
	at = vert ? my : mx;
	if (at < p)
		code = vert ? 2 : 6;			/* a line up, left */
	else if (at >= p + pl)
		code = vert ? 3 : 7;
	else if (!(k & (vert ? VSLIDE : HSLIDE)))
		return 1;
	else if (at < s)
		code = vert ? 0 : 4;			/* a page */
	else if (at >= s + sl)
		code = vert ? 1 : 5;
	if (code >= 0) {
		msg(24, h, code, 0, 0, 0);
		held.code = code; held.g = g; held.next = now_ms() + 300;
		return 1;
	}
	/* drag the slider: shown as it goes, told to the program at the end */
	pos = vert ? g->vpos : g->hpos;
	while (btn & 1) {
		int off = (vert ? my : mx) - at, n;

		n = pl > sl ? pos + (long)off * 1000 / (pl - sl) : 0;
		n = n < 0 ? 0 : n > 1000 ? 1000 : n;
		if (n != (vert ? g->vpos : g->hpos)) {
			if (vert)
				g->vpos = n;
			else
				g->hpos = n;
			draw_gadgets(g);
		}
		next_event(-1);
	}
	msg(vert ? 26 : 25, h, vert ? g->vpos : g->hpos, 0, 0, 0);
	return 1;
}

static int key_code(XKeyEvent *e)
{
	static const struct { KeySym k; unsigned short c; } sp[] = {
		{ XK_Return, 0x1c0d }, { XK_KP_Enter, 0x720d }, { XK_BackSpace, 0x0e08 }, { XK_Tab, 0x0f09 },
		{ XK_Escape, 0x011b }, { XK_Delete, 0x537f }, { XK_Insert, 0x5200 }, { XK_Home, 0x4700 },
		{ XK_Up, 0x4800 }, { XK_Down, 0x5000 }, { XK_Left, 0x4b00 }, { XK_Right, 0x4d00 },
		{ XK_Help, 0x6200 }, { XK_Undo, 0x6100 }, { XK_F11, 0x6200 }, { XK_F12, 0x6100 }, { 0, 0 }
	};
	static const char row[4][13] = { "1234567890-=", "qwertyuiop[]", "asdfghjkl;'`", "\\zxcvbnm,./" };
	static const char first[4] = { 0x02, 0x10, 0x1e, 0x2b };
	KeySym k, k0 = XLookupKeysym(e, 0);
	char b[16];
	const char *q;
	int n, i, sc = 0;

	n = XLookupString(e, b, sizeof b, &k, (XComposeStatus *)0);
	for (i = 0; sp[i].k; i++)
		if (sp[i].k == k0)
			return sp[i].c;
	if (k0 >= XK_F1 && k0 <= XK_F10)
		return (0x3b + k0 - XK_F1 + (kst & 3 ? 0x19 : 0)) << 8;
	if (k0 == ' ')
		sc = 0x39;
	for (i = 0; i < 4 && k0 > ' ' && k0 < 127; i++)
		if ((q = strchr(row[i], (int)k0)) != 0)
			sc = first[i] + (q - row[i]);
	if (e->state & Mod1Mask) {
		if (sc >= 2 && sc <= 0x0d)
			sc += 0x76;
		return sc << 8;
	}
	if (n < 1)
		return sc && (kst & 4) ? sc << 8 : 0;
	return sc << 8 | (b[0] & 0xff);
}

static void run_menu(struct surf *);

static void where(struct surf *s, int x, int y, unsigned int st)
{
	mx = s->x + x; my = s->y + y - s->top;
	kst = (st & ShiftMask ? 2 : 0) | (st & ControlMask ? 4 : 0) | (st & Mod1Mask ? 8 : 0);
}

static void handle(XEvent *e)
{
	struct surf *s = surf_of(e->xany.window);
	int c, b;

	if (!s)
		return;
	switch (e->type) {
	case Expose:
		/* a new window or dialog has the keyboard at once, as on the
		   ST; OpenLook's window manager waits for a click */
		if (s->fresh && (s->kind == GWIN || s->kind == DIALOG))
			XSetInputFocus(dpy, s->win, RevertToPointerRoot, CurrentTime);
		s->fresh = 0;
		surf_show(s, e->xexpose.x, e->xexpose.y - s->top, e->xexpose.width, e->xexpose.height);
		break;
	case KeyPress:
		where(s, e->xkey.x, e->xkey.y, e->xkey.state);
		if ((c = key_code(&e->xkey)) != 0 && kqn < 64)
			kq[kqn++] = c;
		break;
	case MotionNotify:
		where(s, e->xmotion.x, e->xmotion.y, e->xmotion.state);
		break;
	case ButtonPress:
		where(s, e->xbutton.x, e->xbutton.y, e->xbutton.state);
		b = e->xbutton.button == 1 ? 1 : e->xbutton.button == 3 ? 2 : 0;
		if (!b) {				/* a wheel: three lines */
			if (s->kind == GWIN && (e->xbutton.button == 4 || e->xbutton.button == 5))
				for (c = 0; c < 3; c++)
					msg(24, s->g - wins, e->xbutton.button == 4 ? 2 : 3, 0, 0, 0);
			if (s->kind == DIALOG)
				wheel = e->xbutton.button == 4 ? -1 : e->xbutton.button == 5 ? 1 : 0;
			break;
		}
		btn |= b;
		if (e->xbutton.time - click_at < 350 && abs(mx - click_x) < 5 && abs(my - click_y) < 5)
			nclick++;
		else
			nclick = 1;
		click_at = e->xbutton.time; click_x = mx; click_y = my;
		if (b == 1 && s->kind == MENU) {
			run_menu(s);
			break;
		}
		if (b == 1 && s->kind == GWIN && press_gadget(s->g))
			btn &= ~1;
		break;
	case ButtonRelease:
		where(s, e->xbutton.x, e->xbutton.y, e->xbutton.state);
		btn &= ~(e->xbutton.button == 1 ? 1 : e->xbutton.button == 3 ? 2 : 0);
		held.code = -1;
		break;
	case FocusIn:
		if (s->kind == GWIN && top_win != s->g - wins && s->g->open)
			msg(21, s->g - wins, 0, 0, 0, 0);
		break;
	case ConfigureNotify:
		if (s->kind == GWIN && (e->xconfigure.width != s->w || e->xconfigure.height - s->top != s->h))
			msg(27, s->g - wins, s->g->cur[0], s->g->cur[1], s->g->cur[2] + e->xconfigure.width - s->w,
			    s->g->cur[3] + e->xconfigure.height - s->top - s->h);
		break;
	case ClientMessage:
		if ((Atom)e->xclient.data.l[0] == wm_delete && s->kind == GWIN)
			msg(22, s->g - wins, 0, 0, 0, 0);
		break;
	}
}

/* wait for one X event and take it in; ms -1: for ever. 0 when time is up */
static int next_event(long ms)
{
	XEvent e;
	fd_set f;
	struct timeval tv;
	int fd = ConnectionNumber(dpy);

	surf_flush();
	if (!XPending(dpy)) {			/* (sends what is waiting too) */
		FD_ZERO(&f);
		FD_SET(fd, &f);
		tv.tv_sec = ms / 1000;
		tv.tv_usec = ms % 1000 * 1000;
		if (select(fd + 1, &f, (fd_set *)0, (fd_set *)0, ms < 0 ? (struct timeval *)0 : &tv) <= 0)
			return 0;
		if (!XPending(dpy))
			return 1;
	}
	XNextEvent(dpy, &e);
	handle(&e);
	return 1;
}

#define MU_KEYBD	1
#define MU_BUTTON	2
#define MU_M1		4
#define MU_M2		8
#define MU_MESAG	16
#define MU_TIMER	32

/* m1, m2: leave (1) or enter (0), x, y, w, h. out: x, y, buttons, shifts,
 * key, clicks */
static int in_rect(short *m)
{
	int in = mx >= m[1] && mx < m[1] + m[3] && my >= m[2] && my < m[2] + m[4];

	return m[0] ? !in : in;
}

static int multi(int want, int clicks, int mask, int state, short *m1, short *m2, long ms, short *buf, short *out)
{
	long end = now_ms() + ms, t, left;
	int got = 0, b = btn;

	for (;;) {
		/* everything that is there already, then see; but no further
		 * than a change of the button: on a busy machine a click's
		 * press and release are both waiting, and the program has to
		 * see the first before the second is taken in */
		while (btn == b && XPending(dpy) && !mqn && !kqn)
			next_event(0);
		b = btn;
		if ((want & MU_MESAG) && mqn) {
			memcpy(buf, mq[0], 16);
			memmove(mq[0], mq[1], --mqn * 16);
			got |= MU_MESAG;
		}
		if ((want & MU_KEYBD) && kqn) {
			out[4] = kq[0];
			memmove(kq, kq + 1, --kqn * 2);
			got |= MU_KEYBD;
		}
		if ((want & MU_BUTTON) && ((btn & mask) == (state & mask)) != ((clicks & 0x100) != 0)) {
			if ((btn & 1) && (clicks & 0xff) > 1 && nclick == 1) {
				t = now_ms() + 200;		/* perhaps another click */
				while (nclick == 1 && (left = t - now_ms()) > 0)
					next_event(left);
			}
			out[5] = nclick > 0 ? nclick : 1;
			got |= MU_BUTTON;
		}
		if ((want & MU_M1) && in_rect(m1))
			got |= MU_M1;
		if ((want & MU_M2) && in_rect(m2))
			got |= MU_M2;
		t = now_ms();
		if ((want & MU_TIMER) && t - end >= 0)
			got |= MU_TIMER;
		if (got)
			break;
		left = want & MU_TIMER ? end - t : -1;
		if (held.code >= 0 && held.g && (want & MU_MESAG)) {
			long h = held.next - t;		/* an arrow held down repeats */

			if (h <= 0) {
				msg(24, held.g - wins, held.code, 0, 0, 0);
				held.next = t + 60;
				continue;
			}
			if (left < 0 || h < left)
				left = h;
		}
		next_event(left);
	}
	out[0] = mx; out[1] = my; out[2] = btn; out[3] = kst;
	return got;
}

/* ---- the menu bar ------------------------------------------------------------------ */

#define M_BAR(t)	HEAD(OB(t, 0))
#define M_ACTIVE(t)	HEAD(OB(t, M_BAR(t)))
#define M_SCREEN(t)	NEXT(OB(t, M_BAR(t)))

static void draw_menu(void)
{
	struct surf *s;

	for (s = surfs; s && menu; s = s->next)
		if (s->kind == MENU) {
			whole(s);
			box(s->x, s->y, s->w, s->h, 0);
			box(s->x, s->y + s->h - 1, s->w, 1, 1);
			ob_draw(menu, M_ACTIVE(menu), OX(OB(menu, 0)) + OX(OB(menu, M_BAR(menu))),
			    OY(OB(menu, 0)) + OY(OB(menu, M_BAR(menu))), 1);
		}
}

/* a menu bar in every window; without one, in a window of its own */
static void menu_place(void)
{
	struct surf *s, *n;
	unsigned char *a, *l;
	char name[64];
	int w, i, any = 0;

	for (s = surfs; s; s = n) {
		n = s->next;
		if (s->kind == MENU)
			surf_free(s);
	}
	if (!menu)
		return;
	for (i = 1; i <= NWIN; i++)
		if (wins[i].open && wins[i].s->top) {
			surf_new(MENU, 0, 0, sw, MENU_H, "", &wins[i]);
			any = 1;
		}
	if (!any) {
		a = OB(menu, M_ACTIVE(menu));
		l = OB(menu, TAIL(a));
		w = OX(a) + OX(l) + OW(l) + 16;
		sprintf(name, "%.40s", prog_name);
		surf_new(MENU, 0, 0, w, MENU_H, name, (struct gwin *)0);
	}
	draw_menu();
}

static void menu_bar(unsigned char *t)
{
	menu = t;
	menu_place();
}

/* the drop-down of title number n (from 0) */
static int menu_box(int n)
{
	int b = HEAD(OB(menu, M_SCREEN(menu)));

	while (n-- > 0)
		b = NEXT(OB(menu, b));
	return b;
}

static int title_at(int x, int y, int *n)
{
	int a = M_ACTIVE(menu), t, i = 0, tx, ty;

	for (t = HEAD(OB(menu, a)); t >= 0 && t != a; t = NEXT(OB(menu, t)), i++) {
		ob_xy(menu, t, &tx, &ty);
		if (y >= 0 && y < MENU_H && x >= tx && x < tx + OW(OB(menu, t))) {
			*n = i;
			return t;
		}
	}
	return -1;
}

static struct surf *drop(int t, int n, struct surf *bar)
{
	int b = menu_box(n), x, y, rx, ry;
	struct surf *p;
	Window w;

	STATE(OB(menu, t)) |= SELECTED;
	draw_menu();
	ob_xy(menu, b, &x, &y);
	XTranslateCoordinates(dpy, bar->win, RootWindow(dpy, scr), 0, 0, &rx, &ry, &w);
	p = surf_new(POPUP, x, y, OW(OB(menu, b)), OH(OB(menu, b)), "", (struct gwin *)0);
	x += rx - bar->x;
	if (x + p->w > sw)
		x = sw - p->w;
	y = ry + bar->h;
	if (y + p->h > sh && ry - p->h > 0)
		y = ry - p->h;
	XMoveWindow(dpy, p->win, x, y);
	whole(p);
	ob_draw(menu, b, p->x - OX(OB(menu, b)), p->y - OY(OB(menu, b)), 8);
	return p;
}

/* the button is down on the bar: let the user choose. Holding it down and
 * letting go on an entry works, and so does a click, then another */
static void run_menu(struct surf *bar)
{
	struct surf *p = 0;
	int t = -1, n = 0, item = -1, done = 0, moved = 0, t0 = -1;
	XEvent e;

	if (!menu || !bar)
		return;
	XGrabPointer(dpy, bar->win, True, ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
	    GrabModeAsync, GrabModeAsync, None, None, CurrentTime);
	while (!done) {
		struct surf *s;
		int x, y, i = -1, tt, tn = 0;

		/* what is under the mouse now */
		tt = title_at(mx, my, &tn);
		if (p && mx >= p->x && mx < p->x + p->w && my >= p->y && my < p->y + p->h && tt < 0) {
			i = ob_find(menu, menu_box(n), 1, mx, my);
			if (i == menu_box(n) || (i >= 0 && (STATE(OB(menu, i)) & DISABLED)))
				i = -1;
		}
		if (tt >= 0 && tt != t) {
			if (p) {
				surf_free(p);
				STATE(OB(menu, t)) &= ~SELECTED;
			}
			t = tt; n = tn; item = -1;
			if (t0 < 0)
				t0 = t;
			else
				moved = 1;
			p = drop(t, n, bar);
		}
		if (i != item && p) {
			whole(p);
			if (item >= 0)
				ob_change(menu, item, STATE(OB(menu, item)) & ~SELECTED, 1);
			if (i >= 0)
				ob_change(menu, i, STATE(OB(menu, i)) | SELECTED, 1);
			item = i;
		}
		surf_flush();
		XNextEvent(dpy, &e);
		if (e.type != ButtonPress && e.type != ButtonRelease && e.type != MotionNotify) {
			if (e.type == Expose)
				handle(&e);
			else if (e.type == KeyPress && XLookupKeysym(&e.xkey, 0) == XK_Escape)
				item = -1, done = 1;
			continue;
		}
		s = surf_of(e.xany.window);
		x = e.type == MotionNotify ? e.xmotion.x : e.xbutton.x;
		y = e.type == MotionNotify ? e.xmotion.y : e.xbutton.y;
		if (s && (s == p || s == bar))
			mx = s->x + x, my = s->y + y;
		else
			mx = my = -1;
		if (e.type == ButtonRelease && e.xbutton.button == 1) {
			/* on the title it went down on: a click, stay open */
			if (item >= 0 || moved || title_at(mx, my, &tn) < 0)
				done = 1;
			moved = 1;
		}
	}
	XUngrabPointer(dpy, CurrentTime);
	if (item >= 0)
		STATE(OB(menu, item)) &= ~SELECTED;
	if (p)
		surf_free(p);
	btn = 0;
	if (item >= 0) {
		int b = menu_box(n);

		if (mqn < 32) {
			short *m = mq[mqn++];

			m[0] = 10; m[1] = m[2] = 0; m[3] = t; m[4] = item;
			L(m + 5) = (long)menu; m[7] = b;
		}
	} else if (t >= 0) {
		STATE(OB(menu, t)) &= ~SELECTED;
		draw_menu();
	}
}

/* ---- text fields -------------------------------------------------------------------- */

static int field_pos(const char *tmpl, int idx)	/* the idx-th _ */
{
	int i;

	for (i = 0; idx > 0 && tmpl[i]; i++)
		if (tmpl[i] == '_')
			idx--;
	while (tmpl[i] && tmpl[i] != '_')
		i++;
	return i;
}

static void field_cursor(unsigned char *t, int i, int idx)
{
	unsigned char *ted = (unsigned char *)ob_spec(OB(t, i));
	int x, y, n = strlen(T_TMPL(ted));

	ob_xy(t, i, &x, &y);
	ob_just(T_JUST(ted), SYSFONT, n, &x, &y, OW(OB(t, i)), OH(OB(t, i)));
	invert(x + field_pos(T_TMPL(ted), idx) * GW, y - 3, 1, GH + 6);
}

static int in_set(int c, const char *set)
{
	for (; *set; set++) {
		if (set[1] == '.' && set[2] == '.' && set[3]) {
			if (c >= (unsigned char)set[0] && c <= (unsigned char)set[3])
				return 1;
			set += 3;
		} else if (c == (unsigned char)*set)
			return 1;
	}
	return 0;
}

/* may c go where the field says v? as it goes in, or 0 */
static int field_char(int c, int v)
{
	const char *s = 0;
	int up = 1;

	switch (v) {
	case '9': s = "0..9"; break;
	case 'A': s = "A..Z a..z\200..\377"; break;
	case 'N': s = "0..9A..Z a..z\200..\377"; break;
	case 'a': s = "a..zA..Z \200..\377"; up = 0; break;
	case 'n': s = "0..9a..zA..Z \200..\377"; up = 0; break;
	case 'F': s = ":?*a..zA..Z0..9_\200..\377"; break;
	case 'f': s = "a..zA..Z0..9_\200..\377"; break;
	case 'P': s = ".?*a..zA..Z0..9_\\:\200..\377"; break;
	case 'p': s = "a..zA..Z0..9_\\:\200..\377"; break;
	case 'x': return c < 128 ? toupper(c) : c;
	default: return c;
	}
	if (!in_set(c, s))
		return 0;
	return up && c < 128 ? toupper(c) : c;
}

/* a key for field i; the cursor is off while it runs */
static void field_key(unsigned char *t, int i, int key, int *idx)
{
	unsigned char *ted = (unsigned char *)ob_spec(OB(t, i));
	char *s = T_TEXT(ted), *q;
	const char *v = T_VALID(ted), *tm = T_TMPL(ted);
	int n, c = key & 0xff, room = 0, vl = strlen(v), k;

	if (*s == '@')
		*s = 0;
	n = strlen(s);
	for (q = (char *)tm; *q; q++)
		room += *q == '_';
	if (room > T_TXTLEN(ted) - 1)
		room = T_TXTLEN(ted) - 1;
	switch (key) {
	case 0x0e08:
		if (*idx > 0)
			memmove(s + *idx - 1, s + *idx, n - *idx + 1), --*idx;
		break;
	case 0x011b:
		*s = 0;
		*idx = 0;
		break;
	case 0x537f:
		if (*idx < n)
			memmove(s + *idx, s + *idx + 1, n - *idx);
		break;
	case 0x4b00:
		if (*idx > 0)
			--*idx;
		return;
	case 0x4d00:
		if (*idx < n)
			++*idx;
		return;
	default:
		if (c < 32)
			return;
		k = *idx < room ? *idx : room - 1;
		if (k < 0)
			return;
		if (!(k = field_char(c, vl ? v[k < vl ? k : vl - 1] : 'X'))) {
			/* a character of the template itself: go on after it */
			int p = field_pos(tm, *idx), a = *idx, j;

			for (j = p; tm[j] && tm[j] != c; j++)
				a += tm[j] == '_';
			if (!tm[j] || a > room)
				return;
			while (n < a)
				s[n++] = ' ';
			s[n] = 0;
			*idx = a;
			break;
		}
		if (*idx >= room)
			return;
		if (n >= room)
			n = room - 1;
		memmove(s + *idx + 1, s + *idx, n - *idx);
		s[n + 1] = 0;
		s[*idx] = k;
		++*idx;
	}
	ob_show(t, i, 0);
}

/* ---- forms ------------------------------------------------------------------------------ */

static void ob_center(unsigned char *t, short *r)
{
	int x = (sw - OW(t)) / 2, y = MENU_H + (sh - MENU_H - OH(t)) / 2, th;

	OX(t) = x; OY(t) = y;
	r[0] = x; r[1] = y; r[2] = OW(t); r[3] = OH(t);
	if (STATE(t) & OUTLINED)
		r[0] -= 3, r[1] -= 3, r[2] += 6, r[3] += 6;
	if (STATE(t) & SHADOWED) {
		th = (signed char)(ob_spec(t) >> 16);
		th = 2 * (th < 0 ? -th : th);
		r[2] += th; r[3] += th;
	}
}

static void dialog_open(int x, int y, int w, int h)
{
	struct surf *s = surf_kind(DIALOG);

	if (w <= 0 || h <= 0 || (s && s->x == x && s->y == y && s->w == w && s->h == h))
		return;
	surf_new(DIALOG, x, y, w, h, prog_name, (struct gwin *)0);
}

/* the mouse went down on object i: follow it there until it goes up. 1 when
 * it is let go inside */
static int watch(unsigned char *t, int i, int in, int out)
{
	int x, y, is = 1, was = 1;

	ob_xy(t, i, &x, &y);
	ob_change(t, i, in, 1);
	while (btn & 1) {
		next_event(-1);
		is = mx >= x && mx < x + OW(OB(t, i)) && my >= y && my < y + OH(OB(t, i));
		if (is != was)
			ob_change(t, i, is ? in : out, 1);
		was = is;
	}
	return is;
}

/* the click on object i: 0 when it ends the form. *next: the object */
static int form_button(unsigned char *t, int i, int clicks, int *next)
{
	int st = STATE(OB(t, i)), fl = FLAGS(OB(t, i)), cont = 1, p, c, dbl = 0;

	if (fl & TOUCHEXIT) {
		if (clicks == 2)
			dbl = 0x8000;
		cont = 0;
	}
	if ((fl & SELECTABLE) && !(st & DISABLED)) {
		if (fl & RBUTTON) {
			p = ob_parent(t, i);
			for (c = HEAD(OB(t, p)); c >= 0 && c != p; c = NEXT(OB(t, c)))
				if ((FLAGS(OB(t, c)) & RBUTTON) && c != i)
					ob_change(t, c, STATE(OB(t, c)) & ~SELECTED, 1);
			st |= SELECTED;
			ob_change(t, i, st, 1);
		} else if (fl & TOUCHEXIT)
			ob_change(t, i, st ^= SELECTED, 1);
		else if (watch(t, i, st ^ SELECTED, st))
			st ^= SELECTED;
		while (cont && (btn & 1))
			next_event(-1);
	}
	if ((st & SELECTED) && (fl & EXIT))
		cont = 0;
	if (cont && !(fl & EDITABLE))
		i = 0;
	*next = i | dbl;
	return cont;
}

/* the next object from i in steps of d with flag f */
static int form_next(unsigned char *t, int i, int d, int f)
{
	int j = i;

	for (;;) {
		if (d > 0 && j >= 0 && j != i - 0 && (FLAGS(OB(t, j)) & LASTOB))
			return i;
		if (d > 0 && j == i && i > 0 && (FLAGS(OB(t, j)) & LASTOB))
			return i;
		j += d;
		if (j < 0)
			return i;
		if ((FLAGS(OB(t, j)) & f) && !(FLAGS(OB(t, j)) & HIDETREE) && !(STATE(OB(t, j)) & DISABLED))
			return j;
	}
}

static int form_do(unsigned char *t, int start)
{
	int x, y, next, ed = 0, idx = 0, cont = 1, i;
	short out[6];
	struct surf *s;

	ob_xy(t, 0, &x, &y);
	if (!(s = pick(x, y, OW(t), OH(t)))) {
		dialog_open(x - 3, y - 3, OW(t) + 6, OH(t) + 6);
		s = surfs;
		whole(s);
		ob_show(t, 0, 8);
	}
	next = start > 0 ? start : form_next(t, 0, 1, EDITABLE);
	kqn = 0;
	while (cont) {
		whole(s);
		if (next > 0 && next != ed && (FLAGS(OB(t, next)) & EDITABLE)) {
			ed = next;
			idx = T_TEXT((unsigned char *)ob_spec(OB(t, ed)))[0] == '@' ? 0 :
			    strlen(T_TEXT((unsigned char *)ob_spec(OB(t, ed))));
			field_cursor(t, ed, idx);
		}
		next = 0;
		i = multi(MU_KEYBD | MU_BUTTON, 2, 1, 1, (short *)0, (short *)0, 0L, (short *)0, out);
		whole(s);
		if (i & MU_KEYBD) {
			int k = out[4] & 0xffff;

			if (k == 0x1c0d || k == 0x720d) {
				next = form_next(t, 0, 1, DEFAULT);
				if (next > 0) {
					ob_change(t, next, STATE(OB(t, next)) | SELECTED, 1);
					cont = 0;
				}
			} else if (ed && (k == 0x4800 || k == 0x5000 || k == 0x0f09))
				next = form_next(t, ed, k == 0x4800 ? -1 : 1, EDITABLE);
			else if (ed) {
				field_cursor(t, ed, idx);
				field_key(t, ed, k, &idx);
				field_cursor(t, ed, idx);
			}
		}
		if (i & MU_BUTTON) {
			next = ob_find(t, 0, 8, mx, my);
			if (next < 0) {
				XBell(dpy, 0);
				next = 0;
				while (btn & 1)
					next_event(-1);
			} else
				cont = form_button(t, next, out[5], &next);
			while (cont && (btn & 1))
				next_event(-1);
		}
		if (ed && (!cont || (next > 0 && next != ed)))
			field_cursor(t, ed, idx);
	}
	surf_flush();
	return next;
}

/* "[a|b|c]..." into parts; returns what follows the ] */
struct part { const char *s; int n; };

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

static int form_alert(int def, const char *a)
{
	static struct { short w[12]; } ob[4];	/* a tree of a box and its buttons */
	static char label[3][24];
	struct part ic[1], ln[5], bt[3];
	int ni, nl, nb, i, w, h, tw = 0, bw = 0, by, icon = 0, tx, r;
	unsigned char *t = (unsigned char *)ob;
	struct surf *s;

	a = split(a, ic, 1, &ni);
	a = split(a, ln, 5, &nl);
	split(a, bt, 3, &nb);
	if (nb == 0)
		bt[0].s = "OK", bt[0].n = 2, nb = 1;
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
	memset(ob, 0, sizeof ob);
	NEXT(t) = -1; HEAD(t) = 1; TAIL(t) = nb;
	W(t + 6) = G_IBOX;
	OX(t) = (sw - w) / 2; OY(t) = (sh - h) / 2; OW(t) = w; OH(t) = h;
	for (i = 1; i <= nb; i++) {
		unsigned char *o = OB(t, i);

		NEXT(o) = i == nb ? 0 : i + 1; HEAD(o) = TAIL(o) = -1;
		W(o + 6) = G_BUTTON;
		FLAGS(o) = SELECTABLE | EXIT | (i == def ? DEFAULT : 0) | (i == nb ? LASTOB : 0);
		sprintf(label[i - 1], "%.*s", bt[i - 1].n > 20 ? 20 : bt[i - 1].n, bt[i - 1].s);
		L(o + 12) = (long)label[i - 1];
		OX(o) = (w - (nb * bw + (nb - 1) * 16)) / 2 + (i - 1) * (bw + 16); OY(o) = by;
		OW(o) = bw; OH(o) = GH + 4;
	}
	s = surf_new(DIALOG, OX(t), OY(t), w, h, prog_name, (struct gwin *)0);
	whole(s);
	if (tx > 16)
		bits(s->x + 16, s->y + 16, 32, 32, (unsigned char *)alert_icon[icon - 1], 4, 0, 0, TRANS, 1, 0);
	for (i = 0; i < nl; i++)
		text(s->x + tx, s->y + 16 + i * GH, ln[i].s, ln[i].n, 1);
	ob_draw(t, 0, 0, 0, 1);
	r = form_do(t, 0);
	surf_free(s);
	XFlush(dpy);
	return r & 0x7fff;
}

/* ---- the file selector ------------------------------------------------------------------- */

#define FS_ROWS	12
#define FS_W	(46 * GW)
#define FS_LX	(2 * GW)		/* the list */
#define FS_LY	(6 * GH)
#define FS_LW	(28 * GW)
#define FS_H	(FS_LY + FS_ROWS * GH + 2 * GH)
#define FS_BX	(FS_LX + FS_LW + BAR + 3 * GW)	/* the buttons */
#define FS_MAX	2000

struct fsent { char *n; int dir; };
static struct fsent *fsl;
static int fsn;

static int fs_cmp(const void *a, const void *b)
{
	const struct fsent *x = (const struct fsent *)a, *y = (const struct fsent *)b;

	if (x->dir != y->dir)
		return y->dir - x->dir;
	return strcmp(x->n, y->n);
}

/* the folder dir (Unix), files that fit mask. A TOS program has room for
 * 12 characters of a file name: longer ones are left out */
static void fs_read(const char *dir, const char *mask)
{
	DIR *d;
	struct dirent *e;
	struct stat st;
	char p[1300];

	while (fsn > 0)
		free(fsl[--fsn].n);
	if (!fsl && !(fsl = (struct fsent *)malloc(FS_MAX * sizeof *fsl)))
		return;
	if (!(d = opendir(dir)))
		return;
	while ((e = readdir(d)) != 0 && fsn < FS_MAX) {
		if (e->d_name[0] == '.' || strlen(dir) + strlen(e->d_name) > 1200)
			continue;
		sprintf(p, "%s/%s", dir, e->d_name);
		if (stat(p, &st) != 0)
			continue;
		if (!S_ISDIR(st.st_mode) && (strlen(e->d_name) > 12 || !wild(mask, e->d_name)))
			continue;
		fsl[fsn].dir = S_ISDIR(st.st_mode) != 0;
		fsl[fsn].n = (char *)malloc(strlen(e->d_name) + 1);
		strcpy(fsl[fsn++].n, e->d_name);
	}
	closedir(d);
	qsort(fsl, fsn, sizeof *fsl, fs_cmp);
}

static void fs_list(struct surf *s, int top, int sel)
{
	int i, x = s->x + FS_LX, y = s->y + FS_LY, h = FS_ROWS * GH, k, len;
	char b[64];

	frame(x - 1, y - 1, FS_LW + BAR + 2, h + 2, 1, 1);
	box(x, y, FS_LW, h, 0);
	for (i = 0; i < FS_ROWS && top + i < fsn; i++) {
		sprintf(b, " %.25s%s", fsl[top + i].n, fsl[top + i].dir ? "/" : "");
		text(x, y + i * GH, b, strlen(b), 1);
		if (top + i == sel)
			invert(x, y + i * GH, FS_LW, GH);
	}
	x += FS_LW;
	gadget(x, y - 1, BAR + 1, BAR + 1, 1);
	gadget(x, y + h - BAR, BAR + 1, BAR + 1, 2);
	fill(x + 1, y + BAR, BAR - 1, h - 2 * BAR, 2, 4, 1, REPLACE);
	h -= 2 * BAR;
	len = fsn <= FS_ROWS ? h : h * FS_ROWS / fsn;
	if (len < 12)
		len = 12;
	k = fsn > FS_ROWS ? (long)(h - len) * top / (fsn - FS_ROWS) : 0;
	gadget(x, y + BAR + k, BAR + 1, len, 0);
}

static void fs_button(struct surf *s, int row, const char *t, int def)
{
	int x = s->x + FS_BX, y = s->y + FS_LY + row * GH, w = 10 * GW;

	ob_border(x, y, w, GH + 4, def ? -3 : -1, 1);
	box(x, y, w, GH + 4, 0);
	text(x + (w - strlen(t) * GW) / 2, y + 2, t, strlen(t), 1);
}

static void fs_line(struct surf *s, int row, const char *lab, const char *t, int cur)
{
	int x = s->x + 9 * GW, y = s->y + row * GH + 4, n = strlen(t), w = FS_W - 11 * GW, m = w / GW - 1;

	text(s->x + 2 * GW, y, lab, strlen(lab), 1);
	frame(x - 3, y - 3, w + 6, GH + 6, 1, 1);
	box(x - 2, y - 2, w + 4, GH + 4, 0);
	if (n > m)			/* the end of a long one */
		t += n - m, n = m;
	text(x, y, t, n, 1);
	if (cur)
		box(x + n * GW, y - 1, 1, GH + 2, 1);
}

/* path: C:\DIR\*.EXT, changed; name: changed. 1 OK, 0 cancelled */
static int fsel(char *path, char *name, const char *label)
{
	char dir[1100], mask[64], nm[16], line[1200], *q;
	struct surf *s;
	int i, sel = -1, top = 0, r = -1, redo = 1, ev, x, y;
	short out[6];

	for (q = path + strlen(path); q > path && q[-1] != '\\' && q[-1] != ':'; q--)
		;
	sprintf(mask, "%.60s", *q ? q : "*.*");
	{
		char c = *q;

		*q = 0;
		unix_name(path, dir, sizeof dir);
		*q = c;
	}
	if (dir[0] != '/') {			/* from where we are */
		char cwd[1000];

		if (getcwd(cwd, sizeof cwd)) {
			if (strcmp(dir, "."))
				sprintf(line, "%s/%s", cwd, dir);
			else
				strcpy(line, cwd);
			strcpy(dir, line);
		}
	}
	while ((i = strlen(dir)) > 1 && dir[i - 1] == '/')
		dir[i - 1] = 0;
	sprintf(nm, "%.12s", name);
	s = surf_new(DIALOG, (sw - FS_W) / 2, (sh - FS_H) / 2, FS_W, FS_H, label, (struct gwin *)0);
	wheel = 0;
	while (r < 0) {
		whole(s);
		if (redo == 1) {
			fs_read(dir, mask);
			top = 0;
			sel = -1;
		}
		if (redo) {
			box(s->x, s->y, s->w, s->h, 0);
			fs_line(s, 1, "Folder", dir, 0);
			fs_line(s, 3, "File", nm, 1);
			fs_button(s, 0, "OK", 1);
			fs_button(s, 2, "Cancel", 0);
			fs_button(s, 5, "Up", 0);
			fs_button(s, 7, "Home", 0);
			fs_list(s, top, sel);
			redo = 0;
		}
		ev = multi(MU_KEYBD | MU_BUTTON | MU_TIMER, 2, 1, 1, (short *)0, (short *)0, 200L, (short *)0, out);
		whole(s);
		if (wheel) {
			top += 3 * wheel;
			wheel = 0;
			redo = 2;
		}
		if (ev & MU_KEYBD) {
			int k = out[4] & 0xffff, c = k & 0xff;

			i = strlen(nm);
			if (k == 0x1c0d || k == 0x720d)
				r = 1;
			else if (k == 0x011b || k == 0x6100)
				r = 0;
			else if (k == 0x0e08) {
				if (i)
					nm[i - 1] = 0;
			} else if (k == 0x4800 || k == 0x5000) {
				sel += k == 0x4800 ? -1 : 1;
				sel = sel < 0 ? 0 : sel >= fsn ? fsn - 1 : sel;
				if (sel >= 0 && !fsl[sel].dir)
					strcpy(nm, fsl[sel].n);
				if (sel < top)
					top = sel;
				if (sel >= top + FS_ROWS)
					top = sel - FS_ROWS + 1;
			} else if (c > 32 && c != '/' && c != '\\' && i < 12)
				nm[i] = c, nm[i + 1] = 0;
			redo = 2;
		}
		if (ev & MU_BUTTON) {
			x = out[0] - s->x; y = out[1] - s->y;
			if (x >= FS_LX && x < FS_LX + FS_LW && y >= FS_LY && y < FS_LY + FS_ROWS * GH) {
				i = top + (y - FS_LY) / GH;
				if (i < fsn) {
					sel = i;
					redo = 2;
					if (fsl[i].dir) {
						if (strlen(dir) + strlen(fsl[i].n) < 110) {
							if (strcmp(dir, "/"))
								strcat(dir, "/");
							strcat(dir, fsl[i].n);
							redo = 1;
						}
					} else {
						strcpy(nm, fsl[i].n);
						if (out[5] > 1)
							r = 1;
					}
				}
			} else if (x >= FS_LX + FS_LW && x < FS_LX + FS_LW + BAR && y >= FS_LY && y < FS_LY + FS_ROWS * GH) {
				y -= FS_LY;
				i = FS_ROWS * GH;
				top += y < BAR ? -1 : y >= i - BAR ? 1 : y < i / 2 ? -FS_ROWS : FS_ROWS;
				redo = 2;
			} else if (x >= FS_BX && x < FS_BX + 10 * GW && y >= FS_LY) {
				i = (y - FS_LY) / GH;
				if (i <= 1)
					r = 1;
				else if (i <= 3)
					r = 0;
				else if (i == 5 || i == 6) {
					q = strrchr(dir, '/');
					if (q == dir)
						q++;
					*q = 0;
					redo = 1;
				} else if ((i == 7 || i == 8) && getenv("HOME")) {
					sprintf(dir, "%.100s", getenv("HOME"));
					redo = 1;
				}
			}
			while (btn & 1)
				next_event(-1);
		}
		if (top > fsn - FS_ROWS)
			top = fsn - FS_ROWS;
		if (top < 0)
			top = 0;
	}
	surf_free(s);
	XFlush(dpy);
	if (r) {
		sprintf(path, "C:%s%s%s", dir, strcmp(dir, "/") ? "/" : "", mask);
		for (q = path; *q; q++)
			if (*q == '/')
				*q = '\\';
		strcpy(name, nm);
	}
	return r;
}

/* ---- windows ------------------------------------------------------------------------------ */

static void win_title(struct gwin *g)
{
	const char *n = g->name;

	while (*n == ' ')
		n++;
	XStoreName(dpy, g->s->win, *n ? n : prog_name);
}

/* the part of cur an X window shows: all but the title bar, which is the
 * window manager's */
static void win_area(struct gwin *g, short *r)
{
	int t = HAS_TITLE(g->kind) ? 18 : 0;

	memcpy(r, g->cur, 8);
	r[1] += t;
	r[3] -= t;
}

static void win_redraw(struct gwin *g)
{
	short r[4];

	work_area(g, r);
	msg(20, g - wins, r[0], r[1], r[2], r[3]);
}

static int wind_open(int h, short *r)
{
	struct gwin *g = &wins[h];
	short a[4];

	if (h < 1 || h > NWIN || !g->used || g->open)
		return 0;
	memcpy(g->cur, r, 8);
	memcpy(g->prev, r, 8);
	win_area(g, a);
	g->s = surf_new(GWIN, a[0], a[1], a[2], a[3], prog_name, g);
	g->open = 1;
	win_title(g);
	top_win = draw_win = h;
	menu_place();
	draw_gadgets(g);
	win_redraw(g);
	return 1;
}

static int wind_close(int h)
{
	struct gwin *g = &wins[h];
	int i;

	if (h < 1 || h > NWIN || !g->open)
		return 0;
	surf_free(g->s);
	g->s = 0;
	g->open = 0;
	if (held.g == g)
		held.g = 0;
	for (i = 0; i < mqn; )			/* nothing more about it */
		if (mq[i][0] >= 20 && mq[i][0] < 40 && mq[i][3] == h)
			memmove(mq[i], mq[i + 1], (--mqn - i) * 16);
		else
			i++;
	if (top_win == h) {
		top_win = 0;
		for (i = 1; i <= NWIN; i++)
			if (wins[i].open)
				top_win = i;
		if (top_win)
			XRaiseWindow(dpy, wins[top_win].s->win);
	}
	if (draw_win == h)
		draw_win = top_win;
	for (i = 1; i <= NWIN && !(wins[i].open && wins[i].s->top); i++)
		;
	if (i > NWIN)
		menu_place();		/* back into a window of its own */
	return 1;
}

static void wind_size(struct gwin *g, short *r)
{
	struct surf *s = g->s;
	int grew, w0 = s->w, h0 = s->h;
	short a[4];
	Pixmap p;

	memcpy(g->prev, g->cur, 8);
	memcpy(g->cur, r, 8);
	win_area(g, a);
	s->x = a[0]; s->y = a[1];
	if (a[2] == s->w && a[3] == s->h)
		return;
	grew = a[2] > w0 || a[3] > h0;
	p = XCreatePixmap(dpy, s->win, a[2], a[3], DefaultDepth(dpy, scr));
	XSetClipMask(dpy, gc, None);
	ink(REPLACE, 0);
	XFillRectangle(dpy, p, gc, 0, 0, a[2], a[3]);
	XCopyArea(dpy, s->pix, p, gc, 0, 0, w0, h0, 0, 0);
	XFreePixmap(dpy, s->pix);
	s->pix = p; s->w = a[2]; s->h = a[3];
	XResizeWindow(dpy, s->win, s->w, s->h + s->top);
	draw_gadgets(g);
	whole(s);
	damage(s->x, s->y, s->x + s->w, s->y + s->h);
	if (grew)
		win_redraw(g);
}

static int wind_get(int h, int f, short *o)
{
	struct gwin *g = h >= 1 && h <= NWIN ? &wins[h] : 0;

	o[1] = o[2] = o[3] = o[4] = 0;
	if (f == 10) {				/* the top window */
		o[1] = top_win;
		return 1;
	}
	if (h == 0 && (f == 4 || f == 5 || f == 7 || f == 11)) {	/* the desktop */
		o[1] = 0; o[2] = MENU_H; o[3] = sw; o[4] = sh - MENU_H;
		if (f == 5 || f == 7)
			o[2] = 0, o[4] = sh;
		return 1;
	}
	if (!g || !g->used)
		return h == 0 && f == 12;
	switch (f) {
	case 4: case 11:			/* the work area; the first rectangle */
		if (f == 11)
			draw_win = h;
		if (f == 11 && !g->open)
			return 1;
		work_area(g, o + 1);
		return 1;
	case 5: memcpy(o + 1, g->cur, 8); return 1;
	case 6: memcpy(o + 1, g->prev, 8); return 1;
	case 7: memcpy(o + 1, g->full, 8); return 1;
	case 8: o[1] = g->hpos; return 1;
	case 9: o[1] = g->vpos; return 1;
	case 12: return 1;			/* no second rectangle */
	case 15: o[1] = g->hsize; return 1;
	case 16: o[1] = g->vsize; return 1;
	}
	return 0;
}

static int wind_set(int h, int f, short *v)
{
	struct gwin *g = h >= 1 && h <= NWIN ? &wins[h] : 0;
	int *p = 0;

	if (f == 14)				/* a desktop of its own: there is none */
		return 1;
	if (!g || !g->used)
		return 0;
	switch (f) {
	case 1:
		g->kind = v[0];
		break;
	case 2:
		strncpy(g->name, (char *)L(v), sizeof g->name - 1);
		if (g->open)
			win_title(g);
		return 1;
	case 3:
		strncpy(g->info, (char *)L(v), sizeof g->info - 1);
		break;
	case 5:
		if (g->open)
			wind_size(g, v);
		else
			memcpy(g->cur, v, 8);
		return 1;
	case 8: p = &g->hpos; break;
	case 9: p = &g->vpos; break;
	case 15: p = &g->hsize; break;
	case 16: p = &g->vsize; break;
	case 10:
		if (g->open && top_win != h) {
			top_win = draw_win = h;
			XRaiseWindow(dpy, g->s->win);
		}
		return 1;
	default:
		return 0;
	}
	if (p) {
		if (*p == v[0])
			return 1;
		*p = v[0];
	}
	draw_gadgets(g);
	return 1;
}

/* ---- the AES --------------------------------------------------------------------------------- */

#include <X11/cursorfont.h>

static void graf_mouse(int n)
{
	static const unsigned int shape[] = { XC_left_ptr, XC_xterm, XC_watch, XC_hand2, XC_hand1,
		XC_crosshair, XC_cross, XC_plus };
	static Cursor cur[8];
	static int is = 0;
	struct surf *s;

	if (n < 0 || n > 7 || n == is)
		return;				/* 255 the program's own, 256 off, 257 on */
	is = n;
	if (!cur[n])
		cur[n] = XCreateFontCursor(dpy, shape[n]);
	for (s = surfs; s; s = s->next)
		XDefineCursor(dpy, s->win, cur[n]);
}

static void aes(unsigned char *pb)
{
	short *ctl = (short *)L(pb), *glob = (short *)L(pb + 4), *in = (short *)L(pb + 8),
	    *out = (short *)L(pb + 12), o6[6];
	long *ain = (long *)L(pb + 16), *aout = (long *)L(pb + 20);
	int op = ctl[0], r = 1, i;
	unsigned char *t = (unsigned char *)(ctl[3] > 0 ? ain[0] : 0);
	static char scrap[256];

	rsc_global = glob;
	if (verbose > 1)
		say("AES %d", op);
	if (op != 10)
		x_open();
	switch (op) {
	case 10:			/* appl_init: AES 3.2, one program, id 0 */
		x_open();
		glob[0] = 0x0320; glob[1] = 1; glob[2] = 0;
		glob[10] = DefaultDepth(dpy, scr) >= 4 ? 4 : 1;	/* planes */
		r = 0;
		held.code = -1;
		break;
	case 12:			/* appl_write: to ourselves */
		if (in[0] == 0 && in[1] == 16 && mqn < 32)
			memcpy(mq[mqn++], (short *)ain[0], 16);
		break;
	case 13:			/* appl_find */
		r = -1;
		break;
	case 19:			/* appl_exit */
		break;
	case 20:			/* evnt_keybd */
		multi(MU_KEYBD, 0, 0, 0, (short *)0, (short *)0, 0L, (short *)0, o6);
		r = o6[4];
		break;
	case 21:			/* evnt_button */
		multi(MU_BUTTON, in[0], in[1], in[2], (short *)0, (short *)0, 0L, (short *)0, o6);
		memcpy(out + 1, o6, 8);
		r = o6[5];
		break;
	case 22:			/* evnt_mouse */
		multi(MU_M1, 0, 0, 0, in, (short *)0, 0L, (short *)0, o6);
		memcpy(out + 1, o6, 8);
		break;
	case 23:			/* evnt_mesag */
		multi(MU_MESAG, 0, 0, 0, (short *)0, (short *)0, 0L, (short *)ain[0], o6);
		break;
	case 24:			/* evnt_timer */
		multi(MU_TIMER, 0, 0, 0, (short *)0, (short *)0, (in[0] & 0xffffL) | (long)in[1] << 16, (short *)0, o6);
		break;
	case 25:			/* evnt_multi */
		o6[4] = o6[5] = 0;
		r = multi(in[0], in[1], in[2], in[3], in + 4, in + 9, (in[14] & 0xffffL) | (long)in[15] << 16,
		    (short *)ain[0], o6);
		memcpy(out + 1, o6, 12);
		break;
	case 26:			/* evnt_dclick */
		r = 3;
		break;
	case 30:			/* menu_bar */
		menu_bar(in[0] ? t : 0);
		break;
	case 31:			/* menu_icheck */
		STATE(OB(t, in[0])) = in[1] ? STATE(OB(t, in[0])) | CHECKED : STATE(OB(t, in[0])) & ~CHECKED;
		break;
	case 32:			/* menu_ienable */
		i = in[0] & 0x7fff;
		STATE(OB(t, i)) = in[1] ? STATE(OB(t, i)) & ~DISABLED : STATE(OB(t, i)) | DISABLED;
		if (t == menu && in[0] < 0)
			draw_menu();
		break;
	case 33:			/* menu_tnormal */
		STATE(OB(t, in[0])) = in[1] ? STATE(OB(t, in[0])) & ~SELECTED : STATE(OB(t, in[0])) | SELECTED;
		if (t == menu)
			draw_menu();
		break;
	case 34:			/* menu_text */
		strcpy((char *)L(OB(t, in[0]) + 12), (char *)ain[1]);
		break;
	case 35:			/* menu_register */
		r = -1;
		break;
	case 40: {			/* objc_add: child to parent */
		unsigned char *p = OB(t, in[0]), *c = OB(t, in[1]);

		NEXT(c) = in[0];
		if (TAIL(p) >= 0)
			NEXT(OB(t, TAIL(p))) = in[1];
		else
			HEAD(p) = in[1];
		TAIL(p) = in[1];
		break;
	}
	case 41: {			/* objc_delete */
		int p = ob_parent(t, in[0]), c, q = -1;

		if (p < 0) {
			r = 0;
			break;
		}
		for (c = HEAD(OB(t, p)); c != in[0]; c = NEXT(OB(t, c)))
			q = c;
		if (q < 0)
			HEAD(OB(t, p)) = NEXT(OB(t, c)) == p ? -1 : NEXT(OB(t, c));
		else
			NEXT(OB(t, q)) = NEXT(OB(t, c));
		if (TAIL(OB(t, p)) == c)
			TAIL(OB(t, p)) = q;
		break;
	}
	case 42:			/* objc_draw: object, depth, clip */
		target(pick(in[2], in[3], in[4], in[5]), in[2], in[3], in[4], in[5]);
		if (D.s)
			ob_show(t, in[0], in[1]);
		break;
	case 43:			/* objc_find */
		r = ob_find(t, in[0], in[1], in[2], in[3]);
		break;
	case 44: {			/* objc_offset */
		int x, y;

		ob_xy(t, in[0], &x, &y);
		out[1] = x; out[2] = y;
		break;
	}
	case 46: {			/* objc_edit: object, key, index, what */
		int x, y, idx = in[2];

		ob_xy(t, in[0], &x, &y);
		target(pick(x, y, OW(OB(t, in[0])), OH(OB(t, in[0]))), 0, 0, 32000, 32000);
		if (in[3] == 1) {
			idx = strlen(T_TEXT((unsigned char *)ob_spec(OB(t, in[0]))));
			field_cursor(t, in[0], idx);
		} else if (in[3] == 2) {
			field_cursor(t, in[0], idx);
			field_key(t, in[0], in[1] & 0xffff, &idx);
			field_cursor(t, in[0], idx);
		} else if (in[3] == 3)
			field_cursor(t, in[0], idx);
		out[1] = idx;
		break;
	}
	case 47:			/* objc_change: object, 0, clip, state, redraw */
		target(in[7] ? pick(in[2], in[3], in[4], in[5]) : 0, in[2], in[3], in[4], in[5]);
		ob_change(t, in[0], in[6], in[7]);
		break;
	case 50:			/* form_do */
		r = form_do(t, in[0]);
		break;
	case 51:			/* form_dial: start, grow, shrink, finish */
		if (in[0] == 0)
			dialog_open(in[5], in[6], in[7], in[8]);
		else if (in[0] == 3 && surf_kind(DIALOG))
			surf_free(surf_kind(DIALOG));
		break;
	case 52:			/* form_alert */
		r = form_alert(in[0], (char *)ain[0]);
		break;
	case 53: {			/* form_error */
		char b[80];

		sprintf(b, "[3][TOS error #%d.][Cancel]", in[0]);
		form_alert(1, b);
		break;
	}
	case 54:			/* form_center */
		ob_center(t, out + 1);
		break;
	case 55: {			/* form_keybd: object, key, next */
		int k = in[1] & 0xffff, n = in[2];

		out[2] = k;
		if (k == 0x1c0d || k == 0x720d) {
			n = form_next(t, 0, 1, DEFAULT);
			out[2] = 0;
			if (n > 0) {
				int x, y;

				ob_xy(t, n, &x, &y);
				target(pick(x, y, OW(OB(t, n)), OH(OB(t, n))), 0, 0, 32000, 32000);
				ob_change(t, n, STATE(OB(t, n)) | SELECTED, 1);
				r = 0;
			}
		} else if (k == 0x4800 || k == 0x5000 || k == 0x0f09) {
			n = form_next(t, in[0], k == 0x4800 ? -1 : 1, EDITABLE);
			out[2] = 0;
		}
		out[1] = n;
		break;
	}
	case 56: {			/* form_button: object, clicks */
		int x, y, n = in[0];

		ob_xy(t, in[0], &x, &y);
		target(pick(x, y, OW(OB(t, in[0])), OH(OB(t, in[0]))), 0, 0, 32000, 32000);
		r = form_button(t, in[0], in[1], &n);
		out[1] = n;
		break;
	}
	case 72: case 73: case 74:	/* graf_movebox, growbox, shrinkbox */
		break;
	case 75: {			/* graf_watchbox: 0, object, in, out */
		int x, y;

		ob_xy(t, in[1], &x, &y);
		target(pick(x, y, OW(OB(t, in[1])), OH(OB(t, in[1]))), 0, 0, 32000, 32000);
		r = watch(t, in[1], in[2], in[3]);
		break;
	}
	case 77:			/* graf_handle */
		r = 1; out[1] = GW; out[2] = GH; out[3] = out[4] = 19;
		break;
	case 78:			/* graf_mouse */
		graf_mouse(in[0]);
		break;
	case 79: {			/* graf_mkstate */
		int b = btn;

		while (XPending(dpy)) {
			XEvent e;

			XPeekEvent(dpy, &e);
			if (e.type == KeyPress && kqn >= 60)
				break;
			next_event(0);
			if (btn != b)
				break;		/* seen before the next change */
		}
		surf_flush();
		out[1] = mx; out[2] = my; out[3] = btn; out[4] = kst;
		break;
	}
	case 80:			/* scrp_read */
		strcpy((char *)ain[0], scrap);
		break;
	case 81:			/* scrp_write */
		strncpy(scrap, (char *)ain[0], sizeof scrap - 1);
		break;
	case 90:			/* fsel_input */
	case 91:			/* fsel_exinput: with a title */
		out[1] = fsel((char *)ain[0], (char *)ain[1], op == 91 ? (char *)ain[2] : "Choose a file");
		break;
	case 100:			/* wind_create */
		for (r = 1; r <= NWIN && wins[r].used; r++)
			;
		if (r > NWIN) {
			r = -1;
			break;
		}
		memset(&wins[r], 0, sizeof wins[r]);
		wins[r].used = 1; wins[r].kind = in[0];
		wins[r].hsize = wins[r].vsize = -1;
		memcpy(wins[r].full, in + 1, 8);
		memcpy(wins[r].cur, in + 1, 8);
		break;
	case 101:
		r = wind_open(in[0], in + 1);
		break;
	case 102:
		r = wind_close(in[0]);
		break;
	case 103:			/* wind_delete */
		wind_close(in[0]);
		if (in[0] >= 1 && in[0] <= NWIN)
			wins[in[0]].used = 0;
		break;
	case 104:
		r = wind_get(in[0], in[1], out);
		break;
	case 105:
		r = wind_set(in[0], in[1], in + 2);
		break;
	case 106:			/* wind_find */
		r = 0;
		if (top_win && wins[top_win].open) {
			short *c = wins[top_win].cur;

			if (in[0] >= c[0] && in[1] >= c[1] && in[0] < c[0] + c[2] && in[1] < c[1] + c[3])
				r = top_win;
		}
		break;
	case 107:			/* wind_update */
		if (in[0] == 0)
			surf_flush();
		break;
	case 108: {			/* wind_calc: 1 the work area of, 0 the outside */
		struct gwin g;
		short w[4];

		g.kind = in[1];
		memcpy(g.cur, in + 2, 8);
		work_area(&g, w);
		for (i = 0; i < 4; i++)
			out[1 + i] = in[0] ? w[i] : 2 * in[2 + i] - w[i];
		break;
	}
	case 109:			/* wind_new */
		for (i = 1; i <= NWIN; i++) {
			wind_close(i);
			wins[i].used = 0;
		}
		break;
	case 110:			/* rsrc_load */
		r = rsrc_load((char *)ain[0]);
		if (verbose)
			say("rsrc_load %s: %s", (char *)ain[0], r ? "ok" : "not found");
		break;
	case 111:			/* rsrc_free */
		free(rsc);
		rsc = 0;
		break;
	case 112:			/* rsrc_gaddr */
		aout[0] = rsrc_gaddr(in[0], in[1]);
		r = aout[0] != 0;
		break;
	case 114:			/* rsrc_obfix */
		ob_fix(OB(t, in[0]));
		break;
	case 120:			/* shel_read: our own path, no arguments */
		strcpy((char *)ain[0], prog_path);
		memcpy((char *)ain[1], bp + 0x80, 128);
		if (((unsigned char *)ain[1])[0] == 127)
			((char *)ain[1])[0] = strlen((char *)bp + 0x81);
		break;
	case 125: {			/* shel_envrn: where to put it, "NAME=" */
		char *e = (char *)L(bp + 0x2c), *n = (char *)ain[1];

		L(ain[0]) = 0;
		for (; *e; e += strlen(e) + 1)
			if (strncmp(e, n, strlen(n)) == 0) {
				L(ain[0]) = (long)e + strlen(n);
				break;
			}
		break;
	}
	default:
		if (verbose)
			say("AES %d not supported", op);
		r = 0;
	}
	if (ctl[2] > 0)
		out[0] = r;
}
