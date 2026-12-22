/*
 * asvboot.c - ASVBOOT.PRG: start Atari System V from an IDE disk.
 *
 * A TT's ROM boots ACSI and SCSI disks only, so an IDE disk (a Thunder
 * IDE or another adapter with the Falcon's task file at 0xFFF00000) is
 * never started by it. This program does what U0boot, the first sector
 * of ASV's UNX partition, does after TOS runs it: finds the boot slice
 * in the VTOC, loads the loader its header names, and jumps to it with
 * d4 holding the TOS device number, here 16 (IDE master) or 17 (slave).
 * The loader, patched by bootdev/patch-loader.py, then reads /stand and
 * the kernel over IDE itself (ldacsi.c).
 *
 * Put it in the AUTO folder of a boot floppy or TOS partition, or run it
 * from the desktop. It counts down from 3; any key goes back to TOS.
 *
 * Copyright 2026 Slaapliedje. GNU General Public License version 2.
 */
#include <osbind.h>

typedef unsigned char u8;
typedef unsigned long u32;

#define IDE_REG(o)	(*(volatile u8 *)(0xFFF00000UL + (o)))
#define IDE_DATA	(*(volatile unsigned short *)0xFFF00000UL)
#define R_ERR		0x05
#define R_NSECT		0x09
#define R_LBA0		0x0D
#define R_LBA1		0x11
#define R_LBA2		0x15
#define R_DEVH		0x19
#define R_STAT		0x1D
#define R_CTL		0x39

#define HZ200		(*(volatile u32 *)0x4BA)
#define STACK		0x1BFF00UL	/* the loader's stack: ST-RAM, below it */

static u8 sec[512] __attribute__((aligned(2)));
static int unit;

/* 0 when a byte at a can be read, -1 on a bus error (no adapter) */
extern int asvprobe(volatile u8 *a);
/* copy len bytes src -> dst (overlap allowed), flush the caches, start */
extern void asvstart(const u8 *src, u8 *dst, u32 len, u32 entry, u32 d4, u32 sp);

__asm__(
"	.text\n"
"	.globl	_asvprobe\n"
"_asvprobe:\n"
"	move.l	4(sp),a0\n"
"	move.w	sr,-(sp)\n"
"	or.w	#0x0700,sr\n"
"	move.l	8.w,a1\n"
"	move.l	sp,d1\n"
"	lea	1f(pc),a2\n"
"	move.l	a2,8.w\n"
"	tst.b	(a0)\n"
"	nop\n"
"	moveq	#0,d0\n"
"	bra.s	2f\n"
"1:	move.l	d1,sp\n"
"	moveq	#-1,d0\n"
"2:	move.l	a1,8.w\n"
"	move.w	(sp)+,sr\n"
"	rts\n"
"	.globl	_asvstart\n"
"_asvstart:\n"
"	move.w	#0x2700,sr\n"
"	movem.l	4(sp),d0-d5\n"		/* src dst len entry d4 sp */
"	move.l	d0,a0\n"
"	move.l	d1,a1\n"
"	move.l	d3,a3\n"
"	cmp.l	a1,a0\n"
"	bcc.s	3f\n"
"	add.l	d2,a0\n"		/* src below dst: copy from the end */
"	add.l	d2,a1\n"
"4:	tst.l	d2\n"
"	beq.s	5f\n"
"	move.b	-(a0),-(a1)\n"
"	subq.l	#1,d2\n"
"	bra.s	4b\n"
"3:	tst.l	d2\n"
"	beq.s	5f\n"
"	move.b	(a0)+,(a1)+\n"
"	subq.l	#1,d2\n"
"	bra.s	3b\n"
"5:	movec	cacr,d0\n"
"	or.l	#0x0808,d0\n"		/* clear both caches */
"	movec	d0,cacr\n"
"	move.l	d5,sp\n"
"	jmp	(a3)\n"
);

static void say(const char *s)
{
	Cconws(s);
}

static void sayhex(u32 v)
{
	char b[11];
	int i;

	b[0] = '0';
	b[1] = 'x';
	for (i = 0; i < 8; i++)
		b[2 + i] = "0123456789ABCDEF"[(v >> (28 - 4 * i)) & 15];
	b[10] = 0;
	say(b);
}

static int ide_wait(int mask, int want)
{
	u32 t0 = HZ200;
	int st;

	do {
		st = IDE_REG(R_STAT);
		if ((st & mask) == want)
			return st;
	} while (HZ200 - t0 < 200 * 10);
	return -1;
}

/* n sectors at lba to addr, polled PIO, LBA28 */
static int ide_read(u32 lba, u32 n, u8 *addr)
{
	unsigned short *p = (unsigned short *)addr;
	int i, st;

	while (n > 0) {
		u32 k = n > 256 ? 256 : n, s;

		if (ide_wait(0x80, 0) < 0)
			return -1;
		IDE_REG(R_DEVH) = (u8)(0xE0 | (unit << 4) | ((lba >> 24) & 0x0f));
		if (ide_wait(0x80, 0) < 0)
			return -1;
		IDE_REG(R_ERR) = 0;
		IDE_REG(R_NSECT) = (u8)k;
		IDE_REG(R_LBA0) = (u8)lba;
		IDE_REG(R_LBA1) = (u8)(lba >> 8);
		IDE_REG(R_LBA2) = (u8)(lba >> 16);
		IDE_REG(R_STAT) = 0x20;
		(void)IDE_REG(R_CTL);
		for (s = 0; s < k; s++) {
			st = ide_wait(0x88, 0x08);
			if (st < 0 || (st & 0x21))
				return -1;
			for (i = 256; --i >= 0; )
				*p++ = IDE_DATA;
		}
		lba += k;
		n -= k;
	}
	return 0;
}

static u32 get32(const u8 *p)
{
	return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}

/*
 * The boot slice's header sector on this unit, as U0boot finds it: the
 * UNX partition in the root sector, its VTOC two sectors in, the slice
 * VTOC+32 names or else the first with tag 1 (V_BOOT). 0 if none.
 */
static u32 header(void)
{
	u32 part = 0, sl;
	int i;

	IDE_REG(R_DEVH) = (u8)(0xE0 | (unit << 4));
	(void)IDE_REG(R_CTL);
	if (ide_wait(0xC0, 0x40) < 0)		/* a drive there, ready */
		return 0;
	if (ide_read(0, 1, sec) < 0)
		return 0;
	for (i = 0; i < 4; i++) {
		const u8 *e = sec + 0x1C6 + 12 * i;

		if ((e[0] & 1) && e[1] == 'U' && e[2] == 'N' && e[3] == 'X')
			part = get32(e + 4);
	}
	if (part == 0 || ide_read(part + 2, 1, sec) < 0 || get32(sec + 12) != 0x600DDEEEUL)
		return 0;
	sl = get32(sec + 32);
	if (sl == 0 || sl >= 16)
		for (sl = 0; sl < 16; sl++)
			if (sec[0x48 + 12 * sl] == 0 && sec[0x49 + 12 * sl] == 1)
				break;
	if (sl >= 16)
		return 0;
	return get32(sec + 0x48 + 12 * sl + 4);	/* absolute, as U0boot reads it */
}

int main(void)
{
	long ssp = Super(0L);
	u32 h = 0, count, load, entry, len, t0;
	u8 *buf, name[33];
	int i, keep = 0;

	say("\r\nASVBOOT: Atari System V from IDE\r\n");
	if (asvprobe(&IDE_REG(R_STAT)) < 0 || asvprobe(&IDE_REG(R_CTL)) < 0) {
		say("No IDE interface at 0xF00000.\r\n");
		goto out;
	}
	IDE_REG(R_CTL) = 0x02;			/* nIEN: no interrupt */
	for (unit = 0; unit < 2 && h == 0; unit++)
		h = header();
	unit--;
	if (h == 0) {
		say("No System V disk on IDE (no UNX partition with a boot slice).\r\n");
		goto out;
	}
	if (ide_read(h, 1, sec) < 0 || get32(sec) != 0xABCDEFFFUL) {
		say("The boot slice has no loader header.\r\n");
		goto out;
	}
	count = get32(sec + 4);
	load = get32(sec + 8);
	entry = get32(sec + 0x70);
	for (i = 0; i < 32 && sec[12 + i] >= ' '; i++)
		name[i] = sec[12 + i];
	name[i] = 0;
	len = count * 512;
	if (count == 0 || count > 1024 || load < 0x10000UL || load + len > 0x400000UL ||
	    entry < load || entry >= load + len) {
		say("The loader header is not one this program knows.\r\n");
		goto out;
	}
	buf = (u8 *)Mxalloc(len, 3);		/* TT-RAM if there is some */
	if ((long)buf <= 0)
		buf = (u8 *)Malloc(len);
	if ((long)buf <= 0) {
		say("Not enough memory.\r\n");
		goto out;
	}
	if ((u32)buf < STACK && (u32)buf + len > STACK - 0x1000) {
		say("The load buffer is where the loader's stack goes.\r\n");
		goto out;
	}
	if (((u32)asvstart >= load - 0x1000 && (u32)asvstart < load + len)) {
		say("This program is where the loader goes: run it with less loaded first.\r\n");
		goto out;
	}
	if (ide_read(h + 1, count, buf) < 0) {
		say("Read error on the IDE disk.\r\n");
		goto out;
	}
	say((const char *)name);
	say(unit ? " on the IDE slave, loader at " : " on the IDE master, loader at ");
	sayhex(load);
	say(".\r\nStarting in 3 s; any key for TOS.\r\n");
	while (Cconis())
		(void)Crawcin();
	for (t0 = HZ200; HZ200 - t0 < 600; )
		if (Cconis()) {
			(void)Crawcin();
			keep = 1;
			break;
		}
	if (keep) {
		say("Staying in TOS.\r\n");
		Super(ssp);
		return 0;
	}
	asvstart(buf, (u8 *)load, len, entry, 16 + unit, STACK);
out:
	for (t0 = HZ200; HZ200 - t0 < 600 && !Cconis(); )
		;			/* 3 s to read why, from an AUTO folder */
	Super(ssp);
	return 1;
}
