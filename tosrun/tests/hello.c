/* hello.tos: a TOS program with no C library, for tosrun's first test.
   Prints a line, its command line, writes and reads back a file, and
   exits with Pterm(3). */
static long gd1(short f, long a)            /* GEMDOS f(long) */
{
	register long r __asm__("d0");
	__asm__ volatile ("move.l %2,-(%%sp); move.w %1,-(%%sp); trap #1; addq.l #6,%%sp"
		: "=r"(r) : "g"(f), "g"(a) : "d1", "d2", "a0", "a1", "a2", "memory", "cc");
	return r;
}
static long gd_create(const char *n, short attr)
{
	register long r __asm__("d0");
	__asm__ volatile ("move.w %2,-(%%sp); move.l %1,-(%%sp); move.w #0x3c,-(%%sp); trap #1; addq.l #8,%%sp"
		: "=r"(r) : "g"(n), "g"(attr) : "d1", "d2", "a0", "a1", "a2", "memory", "cc");
	return r;
}
static long gd_open(const char *n, short mode)
{
	register long r __asm__("d0");
	__asm__ volatile ("move.w %2,-(%%sp); move.l %1,-(%%sp); move.w #0x3d,-(%%sp); trap #1; addq.l #8,%%sp"
		: "=r"(r) : "g"(n), "g"(mode) : "d1", "d2", "a0", "a1", "a2", "memory", "cc");
	return r;
}
static long gd_rw(short f, short h, long n, void *b)    /* Fread 0x3f / Fwrite 0x40 */
{
	register long r __asm__("d0");
	__asm__ volatile ("move.l %4,-(%%sp); move.l %3,-(%%sp); move.w %2,-(%%sp); move.w %1,-(%%sp); trap #1; lea 12(%%sp),%%sp"
		: "=r"(r) : "g"(f), "g"(h), "g"(n), "g"(b) : "d1", "d2", "a0", "a1", "a2", "memory", "cc");
	return r;
}
static void gd_close(short h)
{
	__asm__ volatile ("move.w %0,-(%%sp); move.w #0x3e,-(%%sp); trap #1; addq.l #4,%%sp"
		: : "g"(h) : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc");
}
static void pterm(short c)
{
	__asm__ volatile ("move.w %0,-(%%sp); move.w #0x4c,-(%%sp); trap #1" : : "g"(c) : "memory");
	for (;;) ;
}
static void bconout(short c)             /* BIOS Bconout(2, c) */
{
	__asm__ volatile ("move.w %0,-(%%sp); move.w #2,-(%%sp); move.w #3,-(%%sp); trap #13; addq.l #6,%%sp"
		: : "g"(c) : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc");
}
static long xbios_random(void)            /* XBIOS Random() */
{
	register long r __asm__("d0");
	__asm__ volatile ("move.w #17,-(%%sp); trap #14; addq.l #2,%%sp"
		: "=r"(r) : : "d1", "d2", "a0", "a1", "a2", "memory", "cc");
	return r;
}
static long len(const char *s) { long n = 0; while (s[n]) n++; return n; }
static void puts_(const char *s) { gd1(9, (long)s); }     /* Cconws */

static char buf[64];
static char msg[] = "written by hello.tos\r\n";

void start(void *bp)
{
	unsigned char *cmd = (unsigned char *)bp + 0x80;
	long h, n;
	int i;

	puts_("Hello from a TOS program on Unix!\r\n");
	bconout('B'); bconout('I'); bconout('O'); bconout('S'); bconout('\r'); bconout('\n');
	if (xbios_random() & 0xff000000L) puts_("Random() gave a bad value\r\n");
	puts_("command line: [");
	for (i = 0; i < cmd[0] && i < 126; i++)
		buf[i] = cmd[1 + i];
	buf[i] = 0;
	puts_(buf); puts_("]\r\n");
	h = gd_create("HELLO.TXT", 0);
	if (h < 0) { puts_("Fcreate failed\r\n"); pterm(1); }
	gd_rw(0x40, (short)h, len(msg), msg);
	gd_close((short)h);
	h = gd_open("HELLO.TXT", 0);
	if (h < 0) { puts_("Fopen failed\r\n"); pterm(2); }
	n = gd_rw(0x3f, (short)h, sizeof buf - 1, buf);
	gd_close((short)h);
	buf[n > 0 ? n : 0] = 0;
	puts_("read back: "); puts_(buf);
	pterm(3);
}
