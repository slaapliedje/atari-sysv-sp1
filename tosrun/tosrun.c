/*
 * tosrun - run an Atari TOS program (.TOS, .TTP, .PRG) as a Unix process
 * on Atari System V: the first step of a GEM layer in the spirit of A/UX.
 *
 *	tosrun [-m KB] [-v] PROGRAM [ARGUMENTS...]
 *
 * -m: memory for the program beyond its own size (default 1024 KB,
 *     2048 in tosgem)
 *
 * The TT's 68030 runs the program's code directly. tosrun loads and
 * relocates it into its own memory, builds the GEMDOS basepage, and
 * catches the program's operating-system calls:
 *
 *	trap #1  (GEMDOS) arrives as SIGTRAP, the saved pc AT the trap
 *	trap #13 (BIOS), #14 (XBIOS), #2 (AES/VDI) arrive as SIGSYS, the
 *	saved pc after the trap
 *
 * (measured on ASV: it treats trap #1 as a breakpoint and backs the pc up;
 * the others are unknown system calls; in both the saved a7 is 8 bytes
 * below the program's stack). The handler reads the call from
 * the program's stack, carries it out with Unix calls, puts the result in
 * d0 and lets the program go on. One signal per call: about a millisecond
 * on a TT, fine for console and file programs.
 *
 * GEMDOS paths: a drive letter is dropped, backslashes become slashes,
 * and a name that does not exist as written is looked for without regard
 * to case (TOS programs write upper case; Unix names stay as they are).
 * Console calls use the terminal; GEM (AES/VDI) is not there yet: such a
 * program is stopped with a message.
 */
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/siginfo.h>
#include <sys/ucontext.h>
#include <sys/termios.h>
#include <sys/mman.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifdef GEM
#define ROOM	2048		/* KB beyond the program's own size */
#else
#define ROOM	1024
#endif

extern char *optarg;
extern int optind;
static int gdos = 1;			/* tosgem: fonts through GDOS; -G: a system without */
extern int getopt();

#define R_D0	0
#define R_D1	1
#define R_A7	15
#define R_PC	16

/* TOS error codes */
#define EINVFN	(-32L)
#define EFILNF	(-33L)
#define EPTHNF	(-34L)
#define ENHNDL	(-35L)
#define EACCDN	(-36L)
#define EIHNDL	(-37L)
#define ENSMEM	(-39L)
#define EIMBA	(-40L)
#define ENMFIL	(-49L)
#define ERANGE_	(-64L)
#define ERROR	(-1L)

static int verbose;
static unsigned char *bp;		/* the program's basepage */
static long tpa_size;
static unsigned char *dta;		/* the program's DTA (Fsetdta) */
static int raw_tty;
static struct termios tty_saved;

#define NFILES	40
static int fdmap[NFILES];		/* GEMDOS handle -> Unix fd (-1 = closed) */

/* ---- big-endian access to the program's memory (the CPU is big-endian) */
#define W(p)	(*(short *)(p))
#define L(p)	(*(long *)(p))

static void say(const char *fmt, ...);

static int nocase_eq(const char *a, const char *b)
{
	while (*a && tolower((unsigned char)*a) == tolower((unsigned char)*b))
		a++, b++;
	return tolower((unsigned char)*a) == tolower((unsigned char)*b);
}

/* ---- the terminal ------------------------------------------------------ */

static void tty_raw(void)
{
	struct termios t;

	if (raw_tty || !isatty(0) || tcgetattr(0, &tty_saved) < 0)
		return;
	t = tty_saved;
	t.c_lflag &= ~(ICANON | ECHO);
	t.c_iflag &= ~ICRNL;
	t.c_cc[VMIN] = 1;
	t.c_cc[VTIME] = 0;
	if (tcsetattr(0, TCSANOW, &t) == 0)
		raw_tty = 1;
}

static void tty_restore(void)
{
	if (raw_tty) {
		tcsetattr(0, TCSANOW, &tty_saved);
		raw_tty = 0;
	}
}

static int con_getc(void)
{
	unsigned char c;

	tty_raw();
	if (read(0, &c, 1) != 1)
		return 4;		/* end of input: ^D */
	return c == '\n' ? '\r' : c;
}

static int con_ready(void)
{
	struct pollfd p;

	p.fd = 0; p.events = POLLIN; p.revents = 0;
	tty_raw();
	return poll(&p, 1, 0) > 0;
}

static void con_putc(int c)
{
	char ch = c;

	write(1, &ch, 1);
}

static void bye(int code)
{
	tty_restore();
	exit(code & 0xff);
}

static void say(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	tty_restore();
	fprintf(stderr, "tosrun: ");
	vfprintf(stderr, fmt, ap);
	fprintf(stderr, "\n");
	va_end(ap);
}

/* ---- file names ---------------------------------------------------------- */

/* a GEMDOS name (C:\DIR\FILE.TXT) as a Unix path; an existing entry is
   found whatever its case */
static void unix_name(const char *tos, char *out, size_t n)
{
	char tmp[1024], *p, *q, *seg;
	struct stat st;

	if (tos[0] && tos[1] == ':')
		tos += 2;
	strncpy(tmp, tos, sizeof tmp - 1);
	tmp[sizeof tmp - 1] = 0;
	for (p = tmp; *p; p++)
		if (*p == '\\')
			*p = '/';
	out[0] = 0;
	p = tmp;
	if (*p == '/') {
		strcpy(out, "/");
		while (*p == '/')
			p++;
	}
	while (*p) {
		q = strchr(p, '/');
		if (q)
			*q = 0;
		seg = p;
		if (strlen(out) + strlen(seg) + 2 >= n)
			break;
		{
			char try[1024];
			size_t ol = strlen(out);

			sprintf(try, "%s%s%s", out, (ol && out[ol - 1] != '/') ? "/" : "", seg);
			if (stat(try, &st) != 0) {
				DIR *d = opendir(ol ? out : ".");
				struct dirent *e;

				if (d) {
					while ((e = readdir(d)) != 0)
						if (nocase_eq(e->d_name, seg)) {
							sprintf(try, "%s%s%s", out,
							    (ol && out[ol - 1] != '/') ? "/" : "", e->d_name);
							break;
						}
					closedir(d);
				}
			}
			strncpy(out, try, n - 1);
			out[n - 1] = 0;
		}
		if (!q)
			break;
		p = q + 1;
		while (*p == '/')
			p++;
	}
	if (!out[0])
		strcpy(out, ".");
}

static long tos_err(void)
{
	switch (errno) {
	case ENOENT:	return EFILNF;
	case ENOTDIR:	return EPTHNF;
	case EACCES: case EPERM: case EEXIST: case EROFS: case EISDIR:
			return EACCDN;
	case EMFILE: case ENFILE: return ENHNDL;
	case EBADF:	return EIHNDL;
	case ENOMEM:	return ENSMEM;
	}
	return ERROR;
}

/* ---- handles ------------------------------------------------------------- */

static int new_handle(int fd)
{
	int h;

	for (h = 6; h < NFILES; h++)
		if (fdmap[h] < 0) {
			fdmap[h] = fd;
			return h;
		}
	close(fd);
	return -1;
}

static int unix_fd(int h)
{
	if (h < 0 || h >= NFILES)
		return -1;
	return fdmap[h];
}

/* ---- dates ---------------------------------------------------------------- */

static unsigned short dos_time(time_t t)
{
	struct tm *tm = localtime(&t);

	return (tm->tm_hour << 11) | (tm->tm_min << 5) | (tm->tm_sec / 2);
}

static unsigned short dos_date(time_t t)
{
	struct tm *tm = localtime(&t);
	int y = tm->tm_year - 80;

	return ((y < 0 ? 0 : y) << 9) | ((tm->tm_mon + 1) << 5) | tm->tm_mday;
}

/* ---- Fsfirst / Fsnext ---------------------------------------------------- */

static DIR *sdir;
static char spat[256], sdirname[1024];
static int sattr;

static int wild(const char *p, const char *s)	/* TOS wildcards, any case */
{
	/* *.* and * match everything; otherwise a plain glob of * and ? */
	if (strcmp(p, "*.*") == 0 || strcmp(p, "*") == 0)
		return 1;
	while (*p) {
		if (*p == '*') {
			p++;
			if (!*p)
				return 1;
			for (; *s; s++)
				if (wild(p, s))
					return 1;
			return wild(p, s);
		}
		if (!*s)
			return 0;
		if (*p != '?' && tolower((unsigned char)*p) != tolower((unsigned char)*s))
			return 0;
		p++, s++;
	}
	return *s == 0;
}

static long fsnext(void)
{
	struct dirent *e;
	struct stat st;
	char path[1300];

	if (!sdir)
		return ENMFIL;
	while ((e = readdir(sdir)) != 0) {
		int isdir;

		if (!wild(spat, e->d_name))
			continue;
		sprintf(path, "%s/%s", sdirname, e->d_name);
		if (stat(path, &st) != 0)
			continue;
		isdir = S_ISDIR(st.st_mode);
		if (isdir && !(sattr & 0x10))
			continue;
		/* DTA: 21 reserved, attr, time, date, size, name[14] */
		dta[21] = (isdir ? 0x10 : 0) | (st.st_mode & 0200 ? 0 : 0x01);
		W(dta + 22) = dos_time(st.st_mtime);
		W(dta + 24) = dos_date(st.st_mtime);
		L(dta + 26) = isdir ? 0 : st.st_size;
		strncpy((char *)dta + 30, e->d_name, 13);
		dta[43] = 0;
		return 0;
	}
	closedir(sdir);
	sdir = 0;
	return ENMFIL;
}

static long fsfirst(const char *name, int attr)
{
	char u[1024], *slash;

	unix_name(name, u, sizeof u);
	if (sdir)
		closedir(sdir);
	sdir = 0;
	/* the pattern is the last part, as written (it may not exist) */
	{
		const char *t = name, *b;
		b = strrchr(t, '\\');
		if (!b) b = strrchr(t, '/');
		if (!b) b = (t[0] && t[1] == ':') ? t + 1 : 0;
		strncpy(spat, b ? b + 1 : t, sizeof spat - 1);
		spat[sizeof spat - 1] = 0;
	}
	/* the directory: everything before the pattern */
	if (strpbrk(name, "\\/") && (slash = strrchr(u, '/')) != 0) {
		*slash = 0;
		strcpy(sdirname, *u ? u : "/");
	} else
		strcpy(sdirname, ".");
	sattr = attr;
	if (!(sdir = opendir(sdirname)))
		return EPTHNF;
	return fsnext() == 0 ? 0 : EFILNF;
}

/* ---- memory --------------------------------------------------------------- */

static long tos_malloc(long n)
{
	void *p;

	if (n == -1)
		return 8L * 1024 * 1024;	/* the largest block we hand out */
	if (n <= 0)
		return 0;
	p = calloc(1, (size_t)n);
	return (long)p;
}

/* ---- the calls -------------------------------------------------------------- */

/* ---- loading ------------------------------------------------------------- */

#ifdef GEM
/*
 * The short way into the AES and VDI. A trap reaches us as a signal, and
 * a signal costs far more than most GEM calls; a blinking cursor alone makes
 * sixty calls a second. Bindings are "trap #2; rts", four bytes, and so is
 * "jmp GATE.w": load() puts that in their place, and the jump in page 0
 * goes to gem_gate. Any other trap #2 still comes as a signal.
 *
 * gem_gate keeps all registers but d0, as the trap does, and moves to a
 * stack of its own (the program's may be small), unless it is on it already:
 * a GEM call can run the program's own drawing code, which calls GEM again.
 */
#define GATE	0x1f00			/* in page 0, above TOS's variables */
static int gate_on;
char *gate_lo, *gate_hi;
static long gem_trap(long d0, long d1);
extern void gem_gate(void);

long gem_gate_c(long d0, long d1)
{
	return gem_trap(d0, d1);
}

__asm__("	.text\n	.globl gem_gate\ngem_gate:\n\
	movem.l %d1-%d7/%a0-%a6,-(%sp)\n\
	fmovem.x %fp0-%fp1,-(%sp)\n\
	move.l %sp,%a2\n\
	move.l gate_lo,%d2\n\
	cmp.l %sp,%d2\n\
	bcc.b 1f\n\
	move.l gate_hi,%d2\n\
	cmp.l %sp,%d2\n\
	bcc.b 2f\n\
1:	move.l gate_hi,%sp\n\
2:	move.l %d1,-(%sp)\n\
	move.l %d0,-(%sp)\n\
	jsr gem_gate_c\n\
	move.l %a2,%sp\n\
	fmovem.x (%sp)+,%fp0-%fp1\n\
	movem.l (%sp)+,%d1-%d7/%a0-%a6\n\
	rts\n");

static void gate_patch(unsigned char *t, long len)
{
	long i, n = 0;

	for (i = 0; i + 4 <= len; i += 2)
		if (L(t + i) == 0x4e424e75) {		/* trap #2; rts */
			L(t + i) = 0x4ef80000 | GATE;	/* jmp GATE.w */
			n++;
		}
	if (verbose)
		say("%ld GEM bindings go straight to tosgem", n);
}
#endif

/* a program file into memory of its own, relocated, with a basepage and
 * room bytes for its heap and stack; 0 (said why) when it will not go */
static unsigned char *load(FILE *f, const char *name, long room)
{
	unsigned char hdr[28], *tpa, *text, *rel;
	long tlen, dlen, blen, slen, size, n, at, fix, i;

	if (fread(hdr, 1, 28, f) != 28 || W(hdr) != 0x601a) {
		say("%s is not a TOS program", name);
		return 0;
	}
	tlen = L(hdr + 2); dlen = L(hdr + 6); blen = L(hdr + 10); slen = L(hdr + 14);
	/* the program's area: itself plus room for its heap and stack (TOS
	   would give it all free memory; -m sets the room) */
	size = ((256 + tlen + dlen + blen + room) + 4095) & ~4095L;
	if (!(tpa = calloc(1, (size_t)size))) {
		say("no memory for %s: %ld KB", name, size / 1024);
		return 0;
	}
	text = tpa + 256;
	if (fread(text, 1, tlen + dlen, f) != (size_t)(tlen + dlen)) {
		say("%s is cut short", name);
		free(tpa);
		return 0;
	}
	/* relocation: after the symbols, a first offset then the byte stream */
	if (fseek(f, 28 + tlen + dlen + slen, SEEK_SET) == 0 && W(hdr + 26) == 0) {
		unsigned char l4[4];
		if (fread(l4, 1, 4, f) == 4 && (fix = L(l4)) != 0) {
			at = fix;
			L(text + at) += (long)text;
			rel = malloc(65536);
			while ((n = fread(rel, 1, 65536, f)) > 0)
				for (i = 0; i < n; i++) {
					if (rel[i] == 0)
						goto relocated;
					if (rel[i] == 1) {
						at += 254;
						continue;
					}
					at += rel[i];
					L(text + at) += (long)text;
				}
		relocated:
			free(rel);
		}
	}
#ifdef GEM
	if (gate_on)			/* before a word of it has run */
		gate_patch(text, tlen);
#endif
	memset(text + tlen + dlen, 0, blen);

	/* the basepage */
	L(tpa + 0x00) = (long)tpa;
	L(tpa + 0x04) = (long)tpa + size;
	L(tpa + 0x08) = (long)text;
	L(tpa + 0x0c) = tlen;
	L(tpa + 0x10) = (long)text + tlen;
	L(tpa + 0x14) = dlen;
	L(tpa + 0x18) = (long)text + tlen + dlen;
	L(tpa + 0x1c) = blen;
	L(tpa + 0x20) = (long)tpa + 0x80;
	return tpa;
}

/* Pexec 3: load a program and leave it to the caller (an overlay) */
static long pexec_load(const char *name, const unsigned char *cmd, const char *env)
{
	char u[1024];
	unsigned char *p;
	FILE *f;

	unix_name(name, u, sizeof u);
	if (!(f = fopen(u, "rb")))
		return tos_err();
	p = load(f, name, 256 * 1024L);
	fclose(f);
	if (!p)
		return -66;			/* EPLFMT */
	L(p + 0x24) = (long)bp;
	L(p + 0x2c) = env ? (long)env : L(bp + 0x2c);
	if (cmd)
		memcpy(p + 0x80, cmd, 128);
	return (long)p;
}

static long gemdos(unsigned char *sp)
{
	short fn = W(sp);
	unsigned char *a = sp + 2;
	char u[1024], u2[1024];
	int fd, h;
	long r;
	struct stat st;

	switch (fn) {
	case 0x00:			/* Pterm0 */
		bye(0);
	case 0x4c:			/* Pterm */
		bye(W(a));
	case 0x31:			/* Ptermres: nothing stays resident here */
		bye(W(a + 4));
	case 0x01: {			/* Cconin: echoes */
		int c = con_getc();
		con_putc(c == '\r' ? '\n' : c);
		return c;
	}
	case 0x07: case 0x08:		/* Crawcin, Cnecin */
		return con_getc();
	case 0x02:			/* Cconout */
		con_putc(W(a) & 0xff);
		return 0;
	case 0x03:			/* Cauxin */
		return EINVFN;
	case 0x04: case 0x05:		/* Cauxout, Cprnout */
		return 0;
	case 0x06:			/* Crawio */
		if ((W(a) & 0xff) == 0xff)
			return con_ready() ? con_getc() : 0;
		con_putc(W(a) & 0xff);
		return 0;
	case 0x09: {			/* Cconws */
		char *s = (char *)L(a);
		write(1, s, strlen(s));
		return 0;
	}
	case 0x0a: {			/* Cconrs: line input into buf[0]=max */
		unsigned char *b = (unsigned char *)L(a);
		int max = b[0], n = 0, c;

		for (;;) {
			c = con_getc();
			if (c == '\r' || c == 4)
				break;
			if ((c == 8 || c == 127) && n > 0) {
				n--;
				write(1, "\b \b", 3);
				continue;
			}
			if (c < ' ' || n >= max)
				continue;
			b[2 + n++] = c;
			con_putc(c);
		}
		con_putc('\r'); con_putc('\n');
		b[1] = n;
		return n;
	}
	case 0x0b:			/* Cconis */
		return con_ready() ? -1 : 0;
	case 0x10: case 0x11: case 0x12: case 0x13:	/* Cconos, Cprnos, Cauxis, Cauxos */
		return -1;
	case 0x0e:			/* Dsetdrv: drive map, C: only */
		return 1L << 2;
	case 0x19:			/* Dgetdrv */
		return 2;
	case 0x1a:			/* Fsetdta */
		dta = (unsigned char *)L(a);
		return 0;
	case 0x2f:			/* Fgetdta */
		return (long)dta;
	case 0x20:			/* Super */
		/* a Unix process cannot have it, but most programs only want
		   to read low memory, which low_memory() gives them; what
		   touches the hardware ends in on_fault() */
		{
			static int super;

			if (L(a) == 1)
				return super ? -1 : 0;
			super = L(a) == 0;
			return super ? (long)sp : 0;
		}
	case 0x2a: {			/* Tgetdate */
		return dos_date(time(0));
	}
	case 0x2c:			/* Tgettime */
		return dos_time(time(0));
	case 0x2b: case 0x2d:		/* Tsetdate, Tsettime: not ours to change */
		return 0;
	case 0x30:			/* Sversion: GEMDOS 0.25 (TOS 3.06), byte-swapped */
		return 0x1900;
	case 0x36: {			/* Dfree: info, drive */
		long *b = (long *)L(a);
		b[0] = 0x4000; b[1] = 0x8000; b[2] = 512; b[3] = 2;
		return 0;
	}
	case 0x39:			/* Dcreate */
		unix_name((char *)L(a), u, sizeof u);
		return mkdir(u, 0777) == 0 ? 0 : tos_err();
	case 0x3a:			/* Ddelete */
		unix_name((char *)L(a), u, sizeof u);
		return rmdir(u) == 0 ? 0 : tos_err();
	case 0x3b:			/* Dsetpath */
		unix_name((char *)L(a), u, sizeof u);
		return chdir(u) == 0 ? 0 : EPTHNF;
	case 0x47: {			/* Dgetpath: buf, drive */
		char *b = (char *)L(a), *p;
		if (!getcwd(u, sizeof u))
			return EPTHNF;
		for (p = u; *p; p++)
			if (*p == '/')
				*p = '\\';
		strcpy(b, strcmp(u, "\\") == 0 ? "" : u);
		return 0;
	}
	case 0x3c:			/* Fcreate: name, attr */
		unix_name((char *)L(a), u, sizeof u);	/* a new file: the name as written */
		fd = open(u, O_RDWR | O_CREAT | O_TRUNC, 0666);
		if (fd < 0)
			return tos_err();
		h = new_handle(fd);
		return h < 0 ? ENHNDL : h;
	case 0x3d: {			/* Fopen: name, mode */
		int m = W(a + 4) & 3;
		unix_name((char *)L(a), u, sizeof u);
		fd = open(u, m == 0 ? O_RDONLY : m == 1 ? O_WRONLY : O_RDWR);
		if (fd < 0)
			return tos_err();
		h = new_handle(fd);
		return h < 0 ? ENHNDL : h;
	}
	case 0x3e:			/* Fclose */
		h = W(a);
		if (h < 6)
			return 0;	/* the standard handles stay */
		if ((fd = unix_fd(h)) < 0)
			return EIHNDL;
		close(fd);
		fdmap[h] = -1;
		return 0;
	case 0x3f: case 0x40: {		/* Fread, Fwrite: handle, count, buf */
		long n = L(a + 2);
		char *b = (char *)L(a + 6);
		h = W(a);
		if ((fd = unix_fd(h)) < 0)
			return EIHNDL;
		if (fn == 0x3f && fd == 0 && isatty(0)) {	/* a line from the console */
			r = 0;
			tty_restore();
			r = read(0, b, n);
			return r < 0 ? tos_err() : r;
		}
		r = fn == 0x3f ? read(fd, b, n) : write(fd, b, n);
		return r < 0 ? tos_err() : r;
	}
	case 0x41:			/* Fdelete */
		unix_name((char *)L(a), u, sizeof u);
		return unlink(u) == 0 ? 0 : tos_err();
	case 0x42: {			/* Fseek: offset, handle, mode */
		h = W(a + 4);
		if ((fd = unix_fd(h)) < 0)
			return EIHNDL;
		if (isatty(fd))		/* a console never moves: how libraries */
			return 0;	/* tell a terminal from a file */
		r = lseek(fd, L(a), W(a + 6) == 0 ? SEEK_SET : W(a + 6) == 1 ? SEEK_CUR : SEEK_END);
		if (r < 0 && errno == ESPIPE)
			return 0;	/* a pipe is a device too (a failed seek
					   makes mintlib give up on the handle) */
		return r < 0 ? ERANGE_ : r;
	}
	case 0x43:			/* Fattrib: name, set, attr */
		unix_name((char *)L(a), u, sizeof u);
		if (stat(u, &st) != 0)
			return tos_err();
		if (W(a + 4))
			return 0;
		return (S_ISDIR(st.st_mode) ? 0x10 : 0) | (st.st_mode & 0200 ? 0 : 0x01);
	case 0x45:			/* Fdup */
		h = W(a);
		if ((fd = unix_fd(h)) < 0)
			return EIHNDL;
		fd = dup(fd);
		if (fd < 0)
			return ENHNDL;
		h = new_handle(fd);
		return h < 0 ? ENHNDL : h;
	case 0x46: {			/* Fforce: std, nonstd */
		int s = W(a), o = W(a + 2), fs, fo;
		if ((fo = unix_fd(o)) < 0 || s < 0 || s > 5)
			return EIHNDL;
		fs = dup(fo);
		if (fs < 0)
			return ENHNDL;
		if (s <= 2) {
			dup2(fs, s);
			close(fs);
			fdmap[s] = s;
		} else
			fdmap[s] = fs;
		return 0;
	}
	case 0x48:			/* Malloc */
		return tos_malloc(L(a));
	case 0x44:			/* Mxalloc: size, mode */
		return tos_malloc(L(a));
	case 0x49:			/* Mfree */
		if ((unsigned char *)L(a) == bp)
			return 0;
		free((void *)L(a));
		return 0;
	case 0x4a:			/* Mshrink: 0, block, size */
		return 0;
	case 0x4b:			/* Pexec */
		if (W(a) == 3)			/* load, do not start */
			return pexec_load((char *)L(a + 2), (unsigned char *)L(a + 6), (char *)L(a + 10));
		if (verbose)
			say("Pexec %d (starting another program) is not supported yet", W(a));
		return EINVFN;
	case 0x154:			/* Ssystem (MiNT's): mode, arg1, arg2 */
		/* there so that libraries ask it for cookies instead of going
		   to supervisor mode to read the cookie jar; every cookie is
		   missing but the machine's (_CPU, _FPU, _MCH, _VDO), so a
		   program sees a TT with plain TOS, without MiNT */
		switch (W(a)) {
		case -1:		/* is Ssystem there? */
			return 0;
		case 8: {		/* S_GETCOOKIE: arg1 id, arg2 where to put it */
			long v;
			switch (L(a + 2)) {
			case 0x5f435055:	/* _CPU: 68030 */
				v = 30; break;
			case 0x5f465055:	/* _FPU: 68881/68882 */
				v = 0x00040000L; break;
			case 0x5f4d4348:	/* _MCH: TT */
				v = 0x00020000L; break;
			case 0x5f56444f:	/* _VDO: TT video */
				v = 0x00020000L; break;
			default:
				return -1;	/* no such cookie */
			}
			if (L(a + 6)) {
				L((unsigned char *)L(a + 6)) = v;
				return 0;
			}
			return v;
		}
		}
		return EINVFN;
	case 0x4e:			/* Fsfirst: name, attr */
		return fsfirst((char *)L(a), W(a + 4));
	case 0x4f:			/* Fsnext */
		return fsnext();
	case 0x56:			/* Frename: 0, old, new */
		unix_name((char *)L(a + 2), u, sizeof u);
		unix_name((char *)L(a + 6), u2, sizeof u2);
		return rename(u, u2) == 0 ? 0 : tos_err();
	case 0x57: {			/* Fdatime: buf, handle, set */
		unsigned short *b = (unsigned short *)L(a);
		h = W(a + 4);
		if ((fd = unix_fd(h)) < 0)
			return EIHNDL;
		if (W(a + 6))
			return 0;
		if (fstat(fd, &st) != 0)
			return tos_err();
		b[0] = dos_time(st.st_mtime);
		b[1] = dos_date(st.st_mtime);
		return 0;
	}
	}
	if (verbose)
		say("GEMDOS 0x%x not supported", fn);
	return EINVFN;
}

static long bios(unsigned char *sp)
{
	short fn = W(sp);
	unsigned char *a = sp + 2;

	switch (fn) {
	case 1:				/* Bconstat */
		return W(a) == 2 && con_ready() ? -1 : 0;
	case 2:				/* Bconin */
		if (W(a) == 2)
			return con_getc();
		return 0;
	case 3:				/* Bconout */
		if (W(a) == 2 || W(a) == 5)
			con_putc(W(a + 2) & 0xff);
		return 0;
	case 6:				/* Tickcal */
		return 20;
	case 8:				/* Bcostat */
		return -1;
	case 10:			/* Drvmap */
		return 1L << 2;
	case 11:			/* Kbshift */
		return 0;
	case 5:				/* Setexc: report, never install */
		if (L(a + 2) != -1 && verbose)
			say("Setexc %d ignored", W(a));
		return 0;
	}
	if (verbose)
		say("BIOS %d not supported", fn);
	return EINVFN;
}

static long xbios(unsigned char *sp)
{
	short fn = W(sp);

	switch (fn) {
	case 4:				/* Getrez: TT medium would be 4; say ST high */
		return 2;
	case 17:			/* Random */
		return (long)(rand() & 0xffffff);
	case 23: {			/* Gettime */
		time_t t = time(0);
		return ((long)dos_date(t) << 16) | dos_time(t);
	}
	case 38: {			/* Supexec: run it as it is, see Super */
		sigset_t t, old;
		long v;

		/* it may make TOS calls of its own */
		sigemptyset(&t);
		sigaddset(&t, SIGTRAP);
		sigaddset(&t, SIGSYS);
		sigprocmask(SIG_UNBLOCK, &t, &old);
		v = ((long (*)(void)) L(sp + 2))();
		sigprocmask(SIG_SETMASK, &old, (sigset_t *)0);
		return v;
	}
	}
	if (verbose)
		say("XBIOS %d not supported", fn);
	return EINVFN;
}

#ifdef GEM
#include "gem.c"
#endif

/* TOS's low memory, where a program may look for the system variables: a
 * page of ours at address 0 with the cookie jar and the few others that
 * mean something here. Programs read it in supervisor mode, which tosrun
 * lets them think they are in. */
static void low_memory(void)
{
	static long jar[] = {
		0x5f435055, 30,			/* _CPU */
		0x5f465055, 0x00040000L,	/* _FPU */
		0x5f4d4348, 0x00020000L,	/* _MCH: TT */
		0x5f56444f, 0x00020000L,	/* _VDO */
#ifdef GEM
		0, 0,				/* FSMC, below */
#endif
		0, 16
	};
#ifdef GEM
	static long fsmc[4] = { 0x5f535044, 0x0420, 0, 0 };	/* _SPD: SpeedoGDOS */
#endif
	static short os[24];			/* the OS header: TOS 3.06, US */
	int fd = open("/dev/zero", O_RDWR);
	void *p;

#ifdef GEM
	if (gdos)
		jar[8] = 0x46534d43, jar[9] = (long)fsmc;
#endif
	if (fd < 0)
		return;
	p = mmap((caddr_t)0, 8192, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_FIXED, fd, 0);
	close(fd);
	if (p != (void *)0) {
		if (verbose)
			say("no page at address 0: %s", strerror(errno));
		return;
	}
	os[1] = 0x0306;
	L(os + 4) = (long)os;
	{
		static char *volatile zero;	/* not known to the compiler */
		L(zero + 0x5a0) = (long)jar;	/* _p_cookies */
		L(zero + 0x4f2) = (long)os;	/* _sysbase */
		W(zero + 0x446) = 2;		/* _bootdev: C */
		L(zero + 0x4c2) = 4;		/* _drvbits */
#ifdef GEM
		if ((gate_lo = malloc(262144))) {
			gate_hi = gate_lo + 262144 - 16;
			W(zero + GATE) = 0x4ef9;	/* jmp gem_gate */
			L(zero + GATE + 2) = (long)gem_gate;
			gate_on = 1;
		}
#endif
	}
}

static void on_trap(int sig, siginfo_t *si, void *v)
{
	ucontext_t *uc = v;
	greg_t *g = uc->uc_mcontext.gregs;
	unsigned char *pc = (unsigned char *)g[R_PC];
	unsigned char *sp = (unsigned char *)g[R_A7];
	int trap = 0;

	(void) si;
	/* the saved a7 is 8 bytes below the program's stack at the trap
	   (measured; the registers and a7 come back unchanged) */
	sp += 8;
	if (sig == SIGTRAP && W(pc) == 0x4e41) {	/* GEMDOS: the pc is at the trap */
		g[R_PC] += 2;
		trap = 1;
	} else if (sig == SIGSYS && (W(pc - 2) & 0xfff0) == 0x4e40)
		trap = W(pc - 2) & 15;
	else {
		say("signal %d at pc 0x%lx (not a TOS call)", sig, (long)pc);
		bye(127);
	}
	if (verbose > 1)
		say("trap #%d function 0x%x, sp 0x%lx: %04x %04x %04x %04x %04x %04x %04x %04x", trap,
		    W(sp) & 0xffff, (long)sp, W(sp) & 0xffff, W(sp + 2) & 0xffff, W(sp + 4) & 0xffff,
		    W(sp + 6) & 0xffff, W(sp + 8) & 0xffff, W(sp + 10) & 0xffff, W(sp + 12) & 0xffff,
		    W(sp + 14) & 0xffff);
	switch (trap) {
	case 1:
		g[R_D0] = gemdos(sp);
		break;
	case 13:
		g[R_D0] = bios(sp);
		break;
	case 14:
		g[R_D0] = xbios(sp);
		break;
#ifdef GEM
	case 2:
		g[R_D0] = gem_trap(g[R_D0], g[R_D1]);
		break;
#else
	case 2:
		say("the program uses GEM (AES/VDI), which tosrun does not do yet");
		bye(1);
#endif
	default:
		say("trap #%d at pc 0x%lx", trap, (long)pc - 2);
		bye(127);
	}
}

static void on_fault(int sig, siginfo_t *si, void *v)
{
	ucontext_t *uc = v;

	say("the program stopped: signal %d at pc 0x%lx, address 0x%lx", sig,
	    (long)uc->uc_mcontext.gregs[R_PC], si ? (long)si->si_addr : 0L);
	bye(128 + sig);
}

static void usage(void)
{
	fprintf(stderr, "usage: tosrun [-m KB] [-v] PROGRAM [ARGUMENTS...]\n");
	exit(2);
}

#ifdef GEM
/* A path as TOS writes it, C:\\DIR\\FILE, whole whatever directory is current */
static char *tos_path(const char *u)
{
	char cwd[1024], *r, *p;

	cwd[0] = 0;
	if (u[0] != '/' && getcwd(cwd, sizeof cwd - 1) && strcmp(cwd, "/"))
		strcat(cwd, "/");
	else if (u[0] != '/')
		strcpy(cwd, "/");
	while (u[0] == '.' && u[1] == '/')
		u += 2;
	if (!(r = malloc(strlen(cwd) + strlen(u) + 3)))
		return (char *)u;
	sprintf(r, "C:%s%s", cwd, u);
	for (p = r; *p; p++)
		if (*p == '/')
			*p = '\\';
	return r;
}
#else
/* A GEM program is tosgem's: by its name, as on the desktop, or by a trap #2
 * in its text. Returns only if this is no GEM program, or if tosgem or the
 * X library it needs is not there. */
#define TOSGEM	"/opt/sp1/bin/tosgem"
static void try_gem(FILE *f, char **argv, const char *name)
{
	unsigned char hdr[28], b[8192];
	const char *e = strrchr(name, '.');
	long left, n, i;
	char x[4];
	int gem = 0;

	x[0] = 0;
	if (e && strlen(e) == 4)
		for (i = 0; i < 4; i++)		/* the end's 0 too */
			x[i] = tolower((unsigned char)e[i + 1]);
	if (!strcmp(x, "prg") || !strcmp(x, "app") || !strcmp(x, "gtp"))
		gem = 1;
	else if (fread(hdr, 1, 28, f) == 28 && W(hdr) == 0x601a)
		for (left = L(hdr + 2); !gem && left > 0; left -= n) {
			if ((n = fread(b, 1, left < (long)sizeof b ? left : (long)sizeof b, f)) <= 0)
				break;
			for (i = 0; i + 1 < n; i += 2)
				if (b[i] == 0x4e && b[i + 1] == 0x42) {
					gem = 1;
					break;
				}
		}
	rewind(f);
	if (gem && access(TOSGEM, X_OK) == 0 && access("/usr/x11r6/lib/libX11.so.6.1", R_OK) == 0) {
		fcntl(fileno(f), F_SETFD, FD_CLOEXEC);
		execv(TOSGEM, argv);
	}
}
#endif

int main(int argc, char **argv)
{
	unsigned char *tpa, *text;
	long tlen, dlen, blen, kb = ROOM;
	FILE *f;
	struct sigaction sa;
	stack_t ss;
	int i, c;
	/* movea.l 4(sp),a1; movea.l 8(sp),a0; movea.l a0,sp; suba.l a0,a0;
	   jmp (a1): a0 is 0 as GEMDOS leaves it (non-zero would tell the C
	   library's start-up it is a desk accessory, a0 its basepage) */
	static unsigned short go[] = { 0x226f, 0x0004, 0x206f, 0x0008, 0x2e48, 0x91c8, 0x4ed1 };

	while ((c = getopt(argc, argv, "m:vG")) != -1)
		switch (c) {
		case 'm': kb = atol(optarg); break;
		case 'v': verbose++; break;
		case 'G': gdos = 0; break;
		default: usage();
		}
	if (optind >= argc)
		usage();
	if (!(f = fopen(argv[optind], "rb"))) {
		perror(argv[optind]);
		return 1;
	}
#ifdef GEM
	/* files among the arguments by their whole names, then to the program's
	   own directory, where the desktop starts it and its files are */
	for (i = optind + 1; i < argc; i++)
		if (access(argv[i], F_OK) == 0)
			argv[i] = tos_path(argv[i]);
	{
		char *full = tos_path(argv[optind]), *s = strrchr(argv[optind], '/');

		if (s) {
			char *dir = strdup(argv[optind]);

			dir[s == argv[optind] ? 1 : s - argv[optind]] = 0;
			chdir(dir);
			free(dir);
		}
		argv[optind] = full;
	}
#else
	try_gem(f, argv, argv[optind]);
#endif
	low_memory();			/* before load(): the way to the AES starts there */
	if (!(bp = load(f, argv[optind], kb * 1024L)))
		return 1;
	fclose(f);
	tpa = bp;
	text = tpa + 256;
	tpa_size = L(bp + 4) - (long)tpa;
	tlen = L(bp + 0x0c); dlen = L(bp + 0x14); blen = L(bp + 0x1c);
	dta = bp + 0x80;
	{
		/* the environment, then the arguments by the Atari extended
		   argument spec (ARGV): each one whole, however long and
		   whatever it holds; the command line says 127 and carries
		   what fits for programs that read only that */
		static char env[16384];
		char *e = env, *end = env + sizeof env - 2, *cmd = (char *)bp + 0x81;
		int len = 0, whole = 1;

		e += sprintf(e, "PATH=C:\\bin,C:\\usr\\bin") + 1;
		e += sprintf(e, "TERM=%s", getenv("TERM") ? getenv("TERM") : "vt52") + 1;
		if (getenv("HOME"))
			e += sprintf(e, "HOME=%s", getenv("HOME")) + 1;
		strcpy(e, "ARGV="); e += 6;
		for (i = optind; i < argc && e + strlen(argv[i]) + 1 < end; i++) {
			strcpy(e, argv[i]);
			e += strlen(argv[i]) + 1;
		}
		for (i = optind + 1; i < argc; i++) {
			int k = strlen(argv[i]);
			if (len + k + 1 > 125) {
				whole = 0;
				break;
			}
			if (len)
				cmd[len++] = ' ';
			memcpy(cmd + len, argv[i], k);
			len += k;
		}
		cmd[len] = 0;
		bp[0x80] = argc - optind > 1 ? 127 : 0;
#ifdef GEM
		/* most GEM programs know nothing of ARGV and take the length as
		   it stands: the true one, unless an argument would be broken */
		for (i = optind + 1; i < argc && !strchr(argv[i], ' '); i++)
			;
		if (i == argc && argc - optind > 1 && len > 0 && whole)
			bp[0x80] = len;
#endif
		*e = 0;
		L(bp + 0x2c) = (long)env;
	}
	for (i = 0; i < NFILES; i++)
		fdmap[i] = i < 6 ? (i < 3 ? i : (i == 3 ? -1 : 1)) : -1;
	fdmap[0] = 0; fdmap[1] = 1; fdmap[2] = 1;	/* con, con, aux */

#ifdef GEM
	gem_init(argv[optind]);
#endif

	/* the handler runs on its own stack: the program's may be small */
	ss.ss_sp = malloc(262144);	/* GEM calls may nest */
	ss.ss_size = 262144;
	ss.ss_flags = 0;
	sigaltstack(&ss, 0);
	memset(&sa, 0, sizeof sa);
	sa.sa_handler = (void (*)()) on_trap;
	sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
	sigaction(SIGTRAP, &sa, 0);
	sigaction(SIGSYS, &sa, 0);
	sa.sa_handler = (void (*)()) on_fault;
	sigaction(SIGSEGV, &sa, 0);
	sigaction(SIGBUS, &sa, 0);
	sigaction(SIGILL, &sa, 0);
	sigaction(SIGFPE, &sa, 0);
	sigaction(SIGEMT, &sa, 0);
	if (verbose)
		say("text 0x%lx (%ld), data %ld, bss %ld, basepage 0x%lx",
		    (long)text, tlen, dlen, blen, (long)bp);
	fflush(stdout);
	{
		/* the program's stack: the top of the TPA, the basepage at 4(sp) */
		long *sp = (long *)(tpa + tpa_size - 64);
		sp[0] = 0;
		sp[1] = (long)bp;
		((void (*)(void *, void *))go)(text, sp);
	}
	say("the program returned to tosrun");
	return 0;
}
