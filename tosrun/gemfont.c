/* gemfont.c - the scalable fonts of SpeedoGDOS, from the X server.
 * Included by gemvdi.c.
 *
 * A program finds GDOS by vq_gdos and the FSMC cookie, loads the fonts and
 * asks for any size. The typefaces here are the X server's: its ready-made
 * bitmaps where the size is among them, its Speedo outlines (or its own
 * scaling) for the others. Opening an outline takes the server from one to
 * six seconds on a TT, so a font is opened when something must be measured
 * or drawn, not when it is chosen, and stays open.
 *
 * The numbers are Bitstream's, with the 5000 SpeedoGDOS 4.2 adds: a
 * document that names one of them gets the same or the nearest typeface.
 * Four faces make a family: upright, italic, bold, bold italic. */

struct face {
	short	id;
	const char *name, *fam;			/* X: foundry-family */
	const char *wt, *sl;			/* weight and slant of the bitmaps */
	const char *owt;			/* weight of the outline, if there is one */
	char	sp;				/* p proportional, m fixed */
};

static const struct face faces[] = {
	{ 5003, "Helvetica", "adobe-helvetica", "medium", "r", 0, 'p' },
	{ 5004, "Helvetica Italic", "adobe-helvetica", "medium", "o", 0, 'p' },
	{ 5005, "Helvetica Bold", "adobe-helvetica", "bold", "r", 0, 'p' },
	{ 5006, "Helvetica Bold Italic", "adobe-helvetica", "bold", "o", 0, 'p' },
	{ 5011, "Times", "adobe-times", "medium", "r", 0, 'p' },
	{ 5012, "Times Italic", "adobe-times", "medium", "i", 0, 'p' },
	{ 5013, "Times Bold", "adobe-times", "bold", "r", 0, 'p' },
	{ 5014, "Times Bold Italic", "adobe-times", "bold", "i", 0, 'p' },
	{ 5419, "Courier", "bitstream-courier", "medium", "r", "medium", 'm' },
	{ 5582, "Courier Italic", "bitstream-courier", "medium", "i", "medium", 'm' },
	{ 5583, "Courier Bold", "bitstream-courier", "bold", "r", "bold", 'm' },
	{ 5611, "Courier Bold Italic", "bitstream-courier", "bold", "i", "bold", 'm' },
	{ 5648, "Charter", "bitstream-charter", "medium", "r", "medium", 'p' },
	{ 5649, "Charter Italic", "bitstream-charter", "medium", "i", "medium", 'p' },
	{ 5709, "Charter Black", "bitstream-charter", "bold", "r", "black", 'p' },
	{ 5710, "Charter Black Italic", "bitstream-charter", "bold", "i", "black", 'p' },
};
#define NFACE	((int)(sizeof faces / sizeof faces[0]))

static struct {				/* what the server has of a face */
	short	asked, n, outline;
	short	px[24];			/* the bitmaps' pixel sizes */
} have[NFACE];

struct ofont { int face, px; XFontStruct *x; };	/* the open ones */
#define NOPEN	100
static struct ofont ofont[NOPEN];
static int nofont;

static int gdpi = 91;			/* the ST's dots per inch: programs count on them */

static const unsigned char st_latin[128] = {	/* the ST's upper half in Latin-1 */
	199, 252, 233, 226, 228, 224, 229, 231, 234, 235, 232, 239, 238, 236, 196, 197,
	201, 230, 198, 244, 246, 242, 251, 249, 255, 214, 220, 162, 163, 165, 223, 102,
	225, 237, 243, 250, 241, 209, 170, 186, 191, 45, 172, 189, 188, 161, 171, 187,
	227, 245, 216, 248, 111, 79, 192, 195, 213, 168, 180, 43, 182, 169, 174, 84,
	121, 89, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63,
	63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 167, 94, 111,
	97, 223, 71, 112, 83, 115, 181, 116, 70, 84, 79, 100, 111, 102, 101, 78,
	61, 177, 62, 60, 40, 41, 247, 126, 176, 183, 183, 118, 110, 178, 179, 175,
};
#define LATIN(c)	((c) & 0x80 ? st_latin[(c) & 0x7f] : (c) & 0xff)

/* a display of this very machine, whose server can read our files: xdm
 * names it localhost:0 (NAME:0 in images before 1.7) */
static int own_display(const char *d)
{
	struct utsname u;
	int n = strcspn(d, ":");

	if (n == 0 || (n == 4 && !strncmp(d, "unix", 4)) || (n == 9 && !strncmp(d, "localhost", 9)) ||
	    (n == 9 && !strncmp(d, "127.0.0.1", 9)))
		return 1;
	return uname(&u) >= 0 && (int)strlen(u.nodename) == n && !strncmp(d, u.nodename, n);
}

/* The outlines come with tosgem, not with the server: put them on its font
 * path, which it forgets when its last client leaves. Only a server on this
 * machine can read them. */
#define OUTLINES	"/opt/sp1/lib/fonts/Speedo"
static void outline_path(void)
{
	static int done;
	char *d = DisplayString(dpy), **l, **m;
	int n, i;

	if (done++ || !own_display(d) || access(OUTLINES "/fonts.dir", R_OK))
		return;
	if (!(l = XGetFontPath(dpy, &n)))
		return;
	for (i = 0; i < n && !strstr(l[i], "Speedo"); i++)
		;
	if (i == n && (m = (char **)malloc((n + 1) * sizeof *m))) {
		for (i = 0; i < n; i++)
			m[i] = l[i];
		m[n] = OUTLINES;
		XSetFontPath(dpy, m, n + 1);
		XSync(dpy, False);
		free(m);
	}
	XFreeFontPath(l);
}

static void ask_server(int f)
{
	char pat[160];
	char **l;
	int n, i, k, px;

	if (have[f].asked)
		return;
	have[f].asked = 1;
	outline_path();
	sprintf(pat, "-%s-%s-%s-normal--*-*-*-*-*-*-iso8859-1", faces[f].fam, faces[f].wt, faces[f].sl);
	l = XListFonts(dpy, pat, 100, &n);
	for (i = 0; l && i < n; i++) {
		char *q = l[i];

		for (k = 0; k < 7 && q; k++)		/* the 7th field: pixels */
			if ((q = strchr(q, '-')) != 0)
				q++;
		if (!q || (px = atoi(q)) <= 0)
			continue;
		for (k = 0; k < have[f].n && have[f].px[k] != px; k++)
			;
		if (k == have[f].n && k < 24)
			have[f].px[have[f].n++] = px;
	}
	if (l)
		XFreeFontNames(l);
	if (faces[f].owt) {
		sprintf(pat, "-%s-%s-%s-normal--0-0-0-0-%c-0-iso8859-1", faces[f].fam, faces[f].owt, faces[f].sl, faces[f].sp);
		l = XListFonts(dpy, pat, 1, &n);
		have[f].outline = l && n > 0;
		if (l)
			XFreeFontNames(l);
	}
}

static XFontStruct *open_font(int f, int px)
{
	char n[160];
	XFontStruct *x = 0;
	int i, best = 0;

	for (i = 0; i < nofont; i++)
		if (ofont[i].face == f && ofont[i].px == px)
			return ofont[i].x;
	ask_server(f);
	for (i = 0; i < have[f].n; i++)
		if (abs(have[f].px[i] - px) < abs(best - px))
			best = have[f].px[i];
	if (best && abs(best - px) * 100 <= px * 8) {
		sprintf(n, "-%s-%s-%s-normal--%d-*-*-*-*-*-iso8859-1", faces[f].fam, faces[f].wt, faces[f].sl, best);
		x = XLoadQueryFont(dpy, n);
	}
	if (!x) {
		surf_flush();			/* this can take a while */
		XFlush(dpy);
		sprintf(n, "-%s-%s-%s-normal--%d-0-0-0-%c-0-iso8859-1", faces[f].fam,
		    have[f].outline ? faces[f].owt : faces[f].wt, faces[f].sl, px, faces[f].sp);
		x = XLoadQueryFont(dpy, n);
	}
	if (!x && best) {
		sprintf(n, "-%s-%s-%s-normal--%d-*-*-*-*-*-iso8859-1", faces[f].fam, faces[f].wt, faces[f].sl, best);
		x = XLoadQueryFont(dpy, n);
	}
	if (verbose)
		say("font %s, %d pixels: %s", faces[f].name, px, x ? n : "none");
	if (!x)
		x = XLoadQueryFont(dpy, "fixed");
	if (x && nofont < NOPEN) {
		ofont[nofont].face = f; ofont[nofont].px = px; ofont[nofont].x = x;
		nofont++;
	}
	return x;
}

static XFontStruct *vfont(struct vws *v)
{
	int px = (v->pt * gdpi + 36) / 72;

	if (!v->xf) {
		v->xf = open_font(v->face - 1, px < 4 ? 4 : px);
		if (!v->xf)
			v->face = 0;
	}
	return v->xf;
}

static int cwidth(XFontStruct *x, int c)
{
	XCharStruct *s;

	c = LATIN(c);
	if (!x->per_char || c < (int)x->min_char_or_byte2 || c > (int)x->max_char_or_byte2)
		return x->per_char && c != ' ' ? cwidth(x, ' ') : x->max_bounds.width;
	s = &x->per_char[c - x->min_char_or_byte2];
	return s->width;
}

static int swidth(XFontStruct *x, short *s, int n)
{
	int i, w = 0;

	for (i = 0; i < n; i++)
		w += cwidth(x, s[i]);
	return w;
}

/* n characters from x on, in a style. Effects leave the widths alone, as GDOS's
 * do: programs measure a letter once and use that for bold and italic too
 * (AtariWorks does; a real bold font's wider letters were cut off). So bold is
 * the letter thickened, and italic the italic face's letters, each at the
 * upright one's place */
static void styled(struct vws *v, int x, int y, short *s, char *b, int n)
{
	XFontStruct *f = vfont(v), *it = f;
	XTextItem t[256];
	int i, k, m = 1, over = 0;

	if (v->teff & 4) {
		k = (v->pt * gdpi + 36) / 72;
		if (!(it = open_font((v->face - 1) | 1, k < 4 ? 4 : k)))
			it = f;
	}
	if ((v->teff & 1) && v->mode != XOR)
		m += 1 + f->ascent / 24;
	for (i = 0; i < n && it != f; i++) {
		int room = cwidth(f, s[i]), w = cwidth(it, s[i]), in = (room - w) / 2;

		t[i].chars = b + i;
		t[i].nchars = 1;
		t[i].delta = over + in;
		t[i].font = None;
		over = room - w - in;
	}
	XSetFont(dpy, gc, it->fid);
	for (k = 0; k < m; k++)
		if (it != f)
			XDrawText(dpy, D.s->pix, gc, x + k, y, t, n);
		else
			XDrawString(dpy, D.s->pix, gc, x + k, y, b, n);
}

/* text in an X font. off: an x,y for every character from the start, or 0;
 * len: the width to fill, or 0, with the room between the words (words) or
 * the characters */
static void ftext(struct vws *v, int x, int y, short *s, int n, short *off, int len, int words)
{
	XFontStruct *f = vfont(v);
	char b[256];
	int i, k, w, h, asc, gaps = 0, extra = 0, g = 0, fg = v->tcolor;

	if (!f || n <= 0)
		return;
	if (n > 255)
		n = 255;
	for (i = 0; i < n; i++)
		b[i] = LATIN(s[i]);
	asc = f->ascent; h = asc + f->descent;
	w = swidth(f, s, n);
	if (len > 0) {
		for (i = 0; i < n - 1; i++)
			gaps += !words || b[i] == ' ';
		if (gaps)
			extra = len - w, w = len;
	}
	x -= v->thalign == 1 ? w / 2 : v->thalign == 2 ? w : 0;
	switch (v->tvalign) {			/* y: the baseline from here on */
	case 1: y += asc / 2; break;
	case 2: case 5: y += asc; break;
	case 3: case 4: y -= f->descent - 1; break;
	}
	if (!aim(v, x, y - asc, w, h) || !damage(x - h / 2, y - asc, x + w + h / 2, y + f->descent))
		return;
	if (v->mode == REPLACE)
		box(x, y - asc, w, h, 0);
	else if (v->mode == ERASE)
		box(x, y - asc, w, h, fg), fg = 0;
	ink(v->mode == XOR ? XOR : TRANS, fg);
	x -= D.s->x; y -= D.s->y;
	if (off) {
		for (i = 0; i < n; i++)
			styled(v, x + off[2 * i], y + off[2 * i + 1], s + i, b + i, 1);
	} else if (!extra)
		styled(v, x, y, s, b, n);
	else {
		int px = x, a = 0, given = 0;

		for (i = 0; i < n; i++)
			if (i == n - 1 || !words || b[i] == ' ') {
				k = i + 1 - a;
				styled(v, px, y, s + a, b + a, k);
				px += swidth(f, s + a, k);
				if (i < n - 1) {
					g++;
					px += extra * g / gaps - given;
					given = extra * g / gaps;
				}
				a = i + 1;
			}
	}
	if (v->teff & 8)
		XFillRectangle(dpy, D.s->pix, gc, x, y + 1 + h / 16, w, 1 + h / 24);
}

static void size_out(struct vws *v, short *c, short *po)
{
	XFontStruct *f = vfont(v);

	if (!f)
		return;
	po[0] = f->max_bounds.width - 1; po[1] = f->ascent;
	po[2] = f->max_bounds.width; po[3] = f->ascent + f->descent;
	c[2] = 2;
}

/* the calls that differ with GDOS; 1 if this one is done with */
static int font_call(struct vws *v, short *c, short *in, short *p, short *o, short *po)
{
	XFontStruct *f;
	int op = c[0], i, n = c[3];

	switch (op) {
	case 21:				/* vst_font */
		v->xf = 0;
		v->face = 0;
		for (i = 0; i < NFACE; i++)
			if (faces[i].id == in[0] || faces[i].id == in[0] + 5000)
				v->face = i + 1;
		if (v->pt < 4)
			v->pt = 10;
		o[0] = v->face ? faces[v->face - 1].id : 1;
		c[4] = 1;
		return 1;
	case 119:				/* vst_load_fonts */
		o[0] = NFACE;
		c[4] = 1;
		return 1;
	case 120:				/* vst_unload_fonts */
		v->face = 0; v->xf = 0;
		return 1;
	case 130:				/* vqt_name: and is it an outline */
		if (in[0] < 2 || in[0] > NFACE + 1)
			return 0;
		memset(o, 0, 35 * 2);
		o[0] = faces[in[0] - 2].id;
		for (i = 0; faces[in[0] - 2].name[i] && i < 32; i++)
			o[1 + i] = faces[in[0] - 2].name[i];
		o[33] = 1;
		c[4] = 34;
		return 1;
	case 244: case 245: case 251:		/* vst_scratch, vst_error, v_flushcache */
		return 1;
	case 248:				/* vqt_devinfo: no such device */
		po[0] = 0;
		c[2] = 1;
		return 1;
	}
	if (!v->face)
		return 0;
	switch (op) {
	case 8:					/* v_gtext */
		ftext(v, p[0], p[1], in, n, (short *)0, 0, 0);
		return 1;
	case 241:				/* v_ftext, with offsets or without */
		ftext(v, p[0], p[1], in, n, c[1] > n && n > 0 ? p + 2 : (short *)0, 0, 0);
		return 1;
	case 11:
		if (c[5] != 10)
			return 0;
		ftext(v, p[0], p[1], in + 2, n - 2, (short *)0, p[2], in[0]);	/* v_justified */
		return 1;
	case 12:				/* vst_height: the ascent in pixels */
		v->pt = p[1] * 72 / gdpi;
		if (v->pt < 4) v->pt = 4;
		v->xf = 0;
		size_out(v, c, po);
		return 1;
	case 107: {				/* vst_point: the usual sizes */
		static const short pts[] = { 6, 8, 9, 10, 11, 12, 14, 16, 18, 20, 24, 28, 30, 36, 48, 60, 72, 96, 144 };

		for (i = sizeof pts / sizeof pts[0] - 1; i > 0 && pts[i] > in[0]; i--)
			;
		if (v->pt != pts[i])
			v->pt = pts[i], v->xf = 0;
		o[0] = v->pt;
		c[4] = 1;
		if (v->xf)
			size_out(v, c, po);
		else {				/* programs run through the sizes: open nothing */
			i = v->pt * gdpi / 72;
			po[0] = i - 1; po[1] = i * 9 / 10; po[2] = i; po[3] = i * 6 / 5;
			c[2] = 2;
		}
		return 1;
	}
	case 246:				/* vst_arbpt */
		i = in[0] < 4 ? 4 : in[0] > 300 ? 300 : in[0];
		if (v->pt != i)
			v->pt = i, v->xf = 0;
		/* and fall through */
	case 252:				/* vst_setsize: the width follows the height */
		size_out(v, c, po);
		o[0] = op == 246 ? v->pt : in[0];
		c[4] = 1;
		return 1;
	case 253:				/* vst_skew */
		o[0] = 0;
		c[4] = 1;
		return 1;
	}
	if (op != 38 && op != 116 && op != 117 && op != 131 && op != 240 && op != 247)
		return 0;
	if (!(f = vfont(v)))
		return 0;
	i = f->max_bounds.width;
	switch (op) {
	case 38:				/* vqt_attributes */
		o[0] = faces[v->face - 1].id; o[1] = v->tcolor; o[2] = 0;
		o[3] = v->thalign; o[4] = v->tvalign; o[5] = v->mode;
		size_out(v, c, po);
		c[4] = 6;
		return 1;
	case 116: case 240:			/* vqt_extent, vqt_f_extent */
		i = swidth(f, in, n);
		po[0] = po[1] = po[3] = po[6] = 0;
		po[2] = po[4] = i;
		po[5] = po[7] = f->ascent + f->descent;
		c[2] = 4;
		return 1;
	case 117:				/* vqt_width */
		o[0] = in[0];
		po[0] = cwidth(f, in[0]); po[1] = po[2] = po[3] = po[4] = po[5] = 0;
		c[2] = 3; c[4] = 1;
		return 1;
	case 247:				/* vqt_advance: whole pixels, nothing over */
		po[0] = cwidth(f, in[0]); po[1] = po[2] = po[3] = 0;
		po[4] = po[0]; po[5] = po[6] = po[7] = 0;
		c[2] = 4;
		return 1;
	case 131:				/* vqt_fontinfo */
		o[0] = 32; o[1] = 255;
		memset(po, 0, 20);
		po[0] = i; po[1] = f->descent; po[3] = f->descent; po[5] = f->ascent / 2;
		po[7] = f->ascent; po[9] = f->ascent;
		c[4] = 2; c[2] = 5;
		return 1;
	}
	return 0;
}
