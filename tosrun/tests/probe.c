/* probe.tos: the stack pointer before and after each kind of trap, and
   whether registers other than d0 survive */
static long gd1(short f, long a)
{
	register long r __asm__("d0");
	__asm__ volatile ("move.l %2,-(%%sp); move.w %1,-(%%sp); trap #1; addq.l #6,%%sp"
		: "=r"(r) : "g"(f), "g"(a) : "d1", "d2", "a0", "a1", "a2", "memory", "cc");
	return r;
}
static void puts_(const char *s) { gd1(9, (long)s); }
static void hex(unsigned long v)
{
	char b[12]; int i;
	for (i = 0; i < 8; i++) b[i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15];
	b[8] = 0; puts_(b);
}
long before, after, d5, a5;
void start(void *bp)
{
	/* GEMDOS Cconout('.'): push 2 words, trap #1, measure */
	__asm__ volatile ("move.l #0x55555555,%%d5; move.l #0x66666666,%%a5;"
		"move.w #0x2e,-(%%sp); move.w #2,-(%%sp); move.l %%sp,_before; trap #1; move.l %%sp,_after;"
		"move.l %%d5,_d5; move.l %%a5,_a5; addq.l #4,%%sp"
		: : : "d0", "d1", "d2", "d5", "a0", "a1", "a2", "a5", "memory", "cc");
	puts_(" GEMDOS sp before "); hex(before); puts_(" after "); hex(after);
	puts_(" d5 "); hex(d5); puts_(" a5 "); hex(a5); puts_("\r\n");
	/* BIOS Bconout(2,'.') */
	__asm__ volatile ("move.l #0x55555555,%%d5; move.l #0x66666666,%%a5;"
		"move.w #0x2e,-(%%sp); move.w #2,-(%%sp); move.w #3,-(%%sp); move.l %%sp,_before; trap #13; move.l %%sp,_after;"
		"move.l %%d5,_d5; move.l %%a5,_a5; addq.l #6,%%sp"
		: : : "d0", "d1", "d2", "d5", "a0", "a1", "a2", "a5", "memory", "cc");
	puts_(" BIOS sp before "); hex(before); puts_(" after "); hex(after);
	puts_(" d5 "); hex(d5); puts_(" a5 "); hex(a5); puts_("\r\n");
	/* XBIOS Random() */
	__asm__ volatile ("move.w #17,-(%%sp); move.l %%sp,_before; trap #14; move.l %%sp,_after; addq.l #2,%%sp"
		: : : "d0", "d1", "d2", "a0", "a1", "a2", "memory", "cc");
	puts_("XBIOS sp before "); hex(before); puts_(" after "); hex(after); puts_("\r\n");
	__asm__ volatile ("clr.w -(%%sp); trap #1" : : : "memory");
}
