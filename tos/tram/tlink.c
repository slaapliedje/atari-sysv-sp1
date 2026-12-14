/*
 * tlink.c - the ATW800/2's transputer links from TOS. See tlink.h.
 */
#include <string.h>
#include <osbind.h>
#include <mint/cookie.h>
#include "tlink.h"

#define R_IN	0x01
#define R_OUT	0x03
#define R_ISTAT	0x05
#define R_OSTAT	0x07
#define R_RESET	0x11
#define R_ANAL	0x17

#define ATW_ID		0x2063706DUL	/* " cpm" */
#define ATW_WIN		0x200000UL	/* a 2 MB window (a 4 MB card starts so) */

long tl_ms(void)
{
	return *(volatile long *)0x4BA * 5;
}

static void pause_ms(long ms)
{
	long end = tl_ms() + ms + 5;

	while (tl_ms() < end)
		;
}

int tl_canget(tlink *l) { return l->r[R_ISTAT] & 1; }
int tl_canput(tlink *l) { return l->r[R_OSTAT] & 1; }
int tl_getnow(tlink *l) { return l->r[R_IN]; }
void tl_putnow(tlink *l, int b) { l->r[R_OUT] = b; }

int tl_put(tlink *l, int b, long ms)
{
	long end = tl_ms() + ms;

	while (!(l->r[R_OSTAT] & 1))
		if (tl_ms() > end)
			return -1;
	l->r[R_OUT] = b;
	return 0;
}

int tl_get(tlink *l, long ms)
{
	long end = tl_ms() + ms;

	while (!(l->r[R_ISTAT] & 1))
		if (tl_ms() > end)
			return -1;
	return l->r[R_IN];
}

int tl_putword(tlink *l, unsigned long w)
{
	int i;

	for (i = 0; i < 4; i++)
		if (tl_put(l, (w >> (8 * i)) & 0xFF, 200))
			return -1;
	return 0;
}

/* a byte left in the input register survives a reset of the transputer */
static void drain(tlink *l)
{
	int n;

	for (n = 0; n < 64 && (l->r[R_ISTAT] & 1); n++)
		(void)l->r[R_IN];
}

void tl_reset(tlink *l)
{
	l->r[R_RESET] = 1;
	l->r[R_ANAL] = 0;
	pause_ms(20);
	l->r[R_RESET] = 0;
	pause_ms(20);
	drain(l);
}

int tl_alive(tlink *l)
{
	unsigned long w = 0;
	int i, c;

	tl_reset(l);
	if (tl_put(l, 0, 50) || tl_putword(l, 0x80000100UL) || tl_putword(l, 0x5A3C9671UL))
		return 0;
	if (tl_put(l, 1, 50) || tl_putword(l, 0x80000100UL))
		return 0;
	for (i = 0; i < 4; i++) {
		if ((c = tl_get(l, 100)) < 0)
			return 0;
		w |= (unsigned long)c << (8 * i);
	}
	return w == 0x5A3C9671UL;
}

int tl_boot(tlink *l, const unsigned char *code)
{
	int i, n = code[0] + 1;

	tl_reset(l);
	for (i = 0; i < n; i++)
		if (tl_put(l, code[i], 200))
			return -1;
	return 0;
}

/*
 * The card's window. The A0/A1 jumpers put it at 0x(FE)C00000 (the
 * default) or 0x(FE)A00000; the FPGA structures sit at its top, the id
 * block 0xE00 - 24 below it and the FPGA link 0x540 below it. A 4 MB card
 * starts in a 2 MB layout whose upper half mirrors the lower, so either
 * top answers for it. The C011 link is outside the window, next to the
 * bus CPLD's version register (TT 0xFEFFFAD8, Mega STE 0x00DFFA98).
 */
int atw_find(atwcard *card)
{
	static const unsigned long tt[] = { 0xFEE00000UL, 0xFEC00000UL };
	static const unsigned long ste[] = { 0x00E00000UL, 0x00C00000UL };
	const unsigned long *tops;
	unsigned long c011;
	long mch = 0;
	int i;

	memset(card, 0, sizeof *card);
	if (Getcookie(C__MCH, &mch) != C_FOUND)
		mch = 0;
	if ((mch >> 16) >= 2) {			/* TT or later */
		tops = tt;
		c011 = 0xFEFFFAC0UL;
	} else if (mch == 0x00010010L) {	/* Mega STE */
		tops = ste;
		c011 = 0x00DFFA80UL;
	} else
		return -1;
	for (i = 0; i < 2; i++)
		if ((unsigned long)probe_rl((volatile void *)(tops[i] - 0xE00 + 24)) == ATW_ID)
			break;
	if (i == 2)
		return -1;
	card->base = tops[i] - ATW_WIN;
	card->size = ATW_WIN;
	card->fpga.r = (volatile unsigned char *)(tops[i] - 0x540);
	card->fpga.name = "FPGA T425";
	if (probe_rw((volatile void *)(c011 + R_ISTAT - 1)) != -1) {
		card->c011.r = (volatile unsigned char *)c011;
		card->c011.name = "TRAM slot 1";
	}
	return 0;
}
