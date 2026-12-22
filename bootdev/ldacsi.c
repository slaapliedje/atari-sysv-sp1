/*
 * ldacsi.c - Atari System V's boot loader on an ACSI or IDE disk.
 *
 * The loader (UniSoft's "System V Release 4.0 Boot Loader", /stand's boot
 * slice, loaded at 0x1C0000) reads /stand through the kernel's own hd
 * driver and SCSI job layer, compiled into it, over a polled NCR5380.
 * This code takes the place of the one routine that runs a SCSI job on
 * the bus (0x1C3FF4) when the loader was started from an ACSI disk, and
 * runs the job on the ACSI port, or on the Falcon-style IDE interface at
 * 0xFFF00000 (a TT's Thunder IDE and the like), instead. Everything above
 * it - hd, the VTOC, the slices, /stand - stays the loader's. A TT's ROM
 * never boots IDE: ASVBOOT.PRG (bootdev/asvboot.c) starts the loader
 * from TOS with d4 = 16 or 17, as U0boot would.
 *
 * ACSI's DMA moves 16 bytes at a time, so a reply shorter than a sector
 * cannot be read reliably: the identification commands hd sends (TEST
 * UNIT READY, INQUIRY, MODE SENSE, READ CAPACITY, REQUEST SENSE) are
 * answered here, and only READ and WRITE go to the disk, as sp1's
 * driver-acsi does. The size comes from the disk's Atari root sector.
 *
 * Built by build.sh for the room after the loader's BSS (0x1D7AB0; the
 * boot slice, a header and 195 sectors, ends at 0x1D8600), with the loader's entry
 * patched to call ldentry first. Polled, with interrupts masked during a
 * command; the MMU is off, so addresses are physical.
 *
 * Copyright 2026 Slaapliedje. GNU General Public License version 2.
 */

typedef unsigned char u8;
typedef unsigned long u32;

/* the loader's: the job runner's callers, its completion and queue */
#define L_BOOTCTRL	(*(volatile long *)0x1C7DF3)	/* bootcontroller (the SCSI id) */
#define L_BUSY		(*(volatile long *)0x1D551C)
#define L_CUR		(*(volatile long *)0x1D74F8)
#define L_RUNJOB	((u8 *)0x1C3FF4)
#define l_done		((void (*)(u8 *))0x1C3C5C)
#define l_fail		((void (*)(u8 *, long))0x1C4894)
#define l_next		((u8 *(*)(void))0x1C3DBC)
#define l_bootargs	((void (*)(void))0x1C1C38)	/* fills the kernel's bootargs */
#define L_BOOTARGS	(*(u32 **)0x1C82C0)		/* where they are (0x400) */

/* a job (the kernel's SCSI job layer) */
#define J_CDBLEN	10
#define J_SENSE		11
#define J_TARGET	33
#define J_STATUS	35
#define J_DLEN		56
#define J_LEFT		60
#define J_MOVED		64
#define J_DADDR		72
#define J_DPTR		76
#define J_STATE		84
#define J_FLAGS		92		/* bit 0: the sense has been taken */
#define JL(j, o)	(*(long *)((j) + (o)))

/* the ST DMA chip and the MFP line it shares with the floppy */
#define DMA_DATA	(*(volatile unsigned short *)0xFFFF8604)
#define DMA_MODE	(*(volatile unsigned short *)0xFFFF8606)
#define DMA_BOTH	(*(volatile u32 *)0xFFFF8604)
#define DMA_HIGH	(*(volatile u8 *)0xFFFF8609)
#define DMA_MID		(*(volatile u8 *)0xFFFF860B)
#define DMA_LOW		(*(volatile u8 *)0xFFFF860D)
#define MFP_GPIP	(*(volatile u8 *)0xFFFFFA01)
#define ACSI_IRQ()	((MFP_GPIP & 0x20) == 0)

#define IDE_REG(o)	(*(volatile u8 *)(0xFFF00000UL + (o)))
#define IDE_DATA	(*(volatile unsigned short *)0xFFF00000UL)
#define R_ERR		0x05
#define R_NSECT		0x09
#define R_LBA0		0x0D
#define R_LBA1		0x11
#define R_LBA2		0x15
#define R_DEVH		0x19
#define R_STAT		0x1D		/* read: status; write: command */
#define R_CTL		0x39
#define BUS_ACSI	1
#define BUS_IDE		2

#define SPIN_BYTE	200000L		/* a command byte taken */
#define SPIN_DONE	20000000L	/* a command done (seconds on a TT) */

static int boottarget;			/* ACSI target, or IDE unit */
static int bus;			/* set by ldboot either way: past the
					 * loaded image, nothing here is zeroed */
static u32 nblocks;			/* the disk's size, from its root sector */
static u8 sense[18];			/* the last error, for REQUEST SENSE */
static u8 bounce[512] __attribute__((aligned(2)));

/* out of line: inlined, the mint GCC (15.2.0) made the copy
 * move.b (a0)+,(a0,d2.l), which the 68k addresses after the increment
 * - every byte one too far */
static void __attribute__((noinline)) copy(u8 *d, const u8 *s, long n)
{
	while (n-- > 0)
		*d++ = *s++;
}

static void zero(u8 *d, long n)
{
	while (n-- > 0)
		*d++ = 0;
}

static int irq(long spin)
{
	while (spin-- > 0)
		if (ACSI_IRQ())
			return 0;
	return -1;
}

static unsigned short ipl7(void)
{
	unsigned short sr;

	__asm__ volatile("move.w %%sr,%0\n\tor.w &0x0700,%%sr" : "=d"(sr));
	return sr;
}

static void setsr(unsigned short sr)
{
	__asm__ volatile("move.w %0,%%sr" : : "d"(sr));
}

/*
 * One command: cdb (6 bytes, or 10 sent the ICD way) to the target, nsec
 * sectors in or out at addr (ST-RAM, even; 0 sectors: none). The status
 * byte, or -1 when the target did not answer.
 */
static int acsi_cmd(int target, const u8 *cdb, int len, int nsec, u8 *addr, int write)
{
	u8 b[11];
	int n = 0, i, st = -1;
	u32 wr = write ? 0x100 : 0, a = (u32)addr;
	unsigned short sr;

	if (len == 6)
		b[n++] = (u8)((target << 5) | (cdb[0] & 0x1f));
	else
		b[n++] = (u8)((target << 5) | 0x1f);	/* ICD: the SCSI command follows */
	for (i = len == 6 ? 1 : 0; i < len; i++)
		b[n++] = cdb[i];
	sr = ipl7();
	DMA_LOW = (u8)a;
	DMA_MID = (u8)(a >> 8);
	DMA_HIGH = (u8)(a >> 16);
	DMA_MODE = (unsigned short)(wr ^ 0x190);	/* the direction toggled: the FIFO emptied */
	DMA_MODE = (unsigned short)(wr | 0x090);
	DMA_DATA = (unsigned short)nsec;
	DMA_MODE = (unsigned short)(wr | 0x088);
	DMA_BOTH = ((u32)b[0] << 16) | wr | 0x08a;
	for (i = 1; i < n - 1; i++) {
		if (irq(SPIN_BYTE) < 0)
			goto out;
		DMA_BOTH = ((u32)b[i] << 16) | wr | 0x08a;
	}
	if (irq(SPIN_BYTE) < 0)
		goto out;
	DMA_BOTH = ((u32)b[n - 1] << 16) | wr | (nsec ? 0x000 : 0x08a);
	if (irq(SPIN_DONE) < 0)
		goto out;
	DMA_MODE = (unsigned short)(wr | 0x08a);
	st = DMA_DATA & 0xff;
out:
	DMA_MODE = 0x080;
	setsr(sr);
	return st;
}

/* n sectors from lba, by DMA straight to addr when it is even, else
 * through the bounce buffer a sector at a time */
static int acsi_rw(u32 lba, u32 n, u8 *addr, int write)
{
	u8 c[10];

	while (n > 0) {
		u32 k = n > 255 ? 255 : n;
		int odd = ((u32)addr & 1) != 0, st;
		u8 *to = addr;

		if (odd) {
			k = 1;
			to = bounce;
			if (write)
				copy(bounce, addr, 512);
		}
		if (lba + k <= 0x200000UL) {
			c[0] = write ? 0x0a : 0x08;
			c[1] = (u8)((lba >> 16) & 0x1f);
			c[2] = (u8)(lba >> 8);
			c[3] = (u8)lba;
			c[4] = (u8)k;
			c[5] = 0;
			st = acsi_cmd(boottarget, c, 6, (int)k, to, write);
		} else {
			c[0] = write ? 0x2a : 0x28;
			c[1] = 0;
			c[2] = (u8)(lba >> 24);
			c[3] = (u8)(lba >> 16);
			c[4] = (u8)(lba >> 8);
			c[5] = (u8)lba;
			c[6] = 0;
			c[7] = (u8)(k >> 8);
			c[8] = (u8)k;
			c[9] = 0;
			st = acsi_cmd(boottarget, c, 10, (int)k, to, write);
		}
		if (st != 0)
			return -1;
		if (odd && !write)
			copy(addr, bounce, 512);
		addr += k * 512;
		lba += k;
		n -= k;
	}
	return 0;
}

/* the IDE status once (status & mask) == want, or -1 */
static int ide_wait(int mask, int want)
{
	long i;
	int st;

	for (i = 0; i < SPIN_DONE; i++)
		if (((st = IDE_REG(R_STAT)) & mask) == want)
			return st;
	return -1;
}

/* n sectors by polled PIO, LBA28; the 68030 moves words to odd addresses */
static int ide_rw(u32 lba, u32 n, u8 *addr, int write)
{
	unsigned short *p = (unsigned short *)addr;
	int i, st;

	while (n > 0) {
		u32 k = n > 256 ? 256 : n, s;

		if (ide_wait(0x80, 0) < 0)
			return -1;
		IDE_REG(R_DEVH) = (u8)(0xE0 | (boottarget << 4) | ((lba >> 24) & 0x0f));
		if (ide_wait(0x80, 0) < 0)
			return -1;
		IDE_REG(R_ERR) = 0;
		IDE_REG(R_NSECT) = (u8)k;
		IDE_REG(R_LBA0) = (u8)lba;
		IDE_REG(R_LBA1) = (u8)(lba >> 8);
		IDE_REG(R_LBA2) = (u8)(lba >> 16);
		IDE_REG(R_STAT) = write ? 0x30 : 0x20;
		(void)IDE_REG(R_CTL);
		for (s = 0; s < k; s++) {
			st = ide_wait(0x88, 0x08);
			if (st < 0 || (st & 0x21))
				return -1;
			for (i = 256; --i >= 0; )
				if (write)
					IDE_DATA = *p++;
				else
					*p++ = IDE_DATA;
		}
		if (write && ((st = ide_wait(0x80, 0)) < 0 || (st & 0x21)))
			return -1;
		lba += k;
		n -= k;
	}
	return 0;
}

static int disk_rw(u32 lba, u32 n, u8 *addr, int write)
{
	return bus == BUS_IDE ? ide_rw(lba, n, addr, write) : acsi_rw(lba, n, addr, write);
}

static void setsense(int key, int asc)
{
	zero(sense, sizeof sense);
	sense[0] = 0x70;
	sense[2] = (u8)key;
	sense[7] = 10;
	sense[12] = (u8)asc;
}

static void put32(u8 *p, u32 v)
{
	p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v;
}

/* the disk's size: the Atari root sector's hd_siz (0x1C2), else 2 GB */
static void getsize(void)
{
	nblocks = 0x3fffffUL;
	if (disk_rw(0, 1, bounce, 0) == 0) {
		u32 s = ((u32)bounce[0x1c2] << 24) | ((u32)bounce[0x1c3] << 16) |
		    ((u32)bounce[0x1c4] << 8) | bounce[0x1c5];
		if (s > 0 && s < 0x10000000UL)
			nblocks = s;
	}
}

/*
 * MODE SENSE: the header, a block descriptor (unless DBD), and pages 3
 * (format: sectors per track, bytes per sector) and 4 (rigid geometry:
 * cylinders, heads) as asked - hd divides the size by them. A geometry
 * of 16 heads by 63 sectors, the cylinders rounded up. The length.
 */
#define HEADS	16
#define SECTS	63
static long modesense(const u8 *cdb, u8 *r)
{
	int page = cdb[2] & 0x3f, o = 4;
	u32 cyl = (nblocks + HEADS * SECTS - 1) / (HEADS * SECTS);

	zero(r, 64);
	if (!(cdb[1] & 0x08)) {
		r[3] = 8;
		put32(r + 4, nblocks);
		r[10] = 2;		/* 512 */
		o = 12;
	}
	if (page == 3 || page == 0x3f) {
		r[o] = 3;
		r[o + 1] = 0x16;
		r[o + 3] = HEADS;	/* tracks per zone */
		r[o + 11] = SECTS;
		r[o + 12] = 2;		/* 512 */
		o += 24;
	}
	if (page == 4 || page == 0x3f) {
		r[o] = 4;
		r[o + 1] = 0x16;
		r[o + 2] = (u8)(cyl >> 16);
		r[o + 3] = (u8)(cyl >> 8);
		r[o + 4] = (u8)cyl;
		r[o + 5] = HEADS;
		r[o + 20] = 0x1c;	/* 7200 rpm */
		r[o + 21] = 0x20;
		o += 24;
	}
	r[0] = (u8)(o - 1);
	return o;
}

/*
 * One job: 0 done (its status byte set), -1 no such device. What the
 * data phase moved is n.
 */
static int run(u8 *j, long *n)
{
	u8 *cdb = j, *data = (u8 *)JL(j, J_DADDR), r[64];
	long len = JL(j, J_DLEN), want;
	u32 lba = 0, cnt = 0;
	int st = 0;

	*n = 0;
	if (j[J_TARGET] != boottarget)
		return -1;
	switch (cdb[0]) {
	case 0x00:			/* TEST UNIT READY */
	case 0x15:			/* MODE SELECT */
	case 0x1b:			/* START STOP UNIT */
	case 0x1e:			/* PREVENT ALLOW MEDIUM REMOVAL */
	case 0x35:			/* SYNCHRONIZE CACHE */
		break;
	case 0x03:			/* REQUEST SENSE */
		want = cdb[4] < sizeof sense ? cdb[4] : (long)sizeof sense;
		if (want > len)
			want = len;
		copy(data, sense, want);
		*n = want;
		setsense(0, 0);
		break;
	case 0x12:			/* INQUIRY: a direct-access disk */
		zero(r, sizeof r);
		r[2] = 2;		/* SCSI-2 */
		r[3] = 2;
		r[4] = 31;
		copy(r + 8, (const u8 *)(bus == BUS_IDE ? "ATARI   IDE DISK        1.0 " :
		    "ATARI   ACSI DISK       1.0 "), 28);
		want = cdb[4] < 36 ? cdb[4] : 36;
		if (want > len)
			want = len;
		copy(data, r, want);
		*n = want;
		break;
	case 0x1a:			/* MODE SENSE(6) */
		want = modesense(cdb, r);
		if (want > cdb[4])
			want = cdb[4];
		if (want > len)
			want = len;
		copy(data, r, want);
		*n = want;
		break;
	case 0x25:			/* READ CAPACITY */
		put32(r, nblocks - 1);
		put32(r + 4, 512);
		want = len < 8 ? len : 8;
		copy(data, r, want);
		*n = want;
		break;
	case 0x08:			/* READ(6), WRITE(6) */
	case 0x0a:
		lba = ((u32)(cdb[1] & 0x1f) << 16) | ((u32)cdb[2] << 8) | cdb[3];
		cnt = cdb[4] ? cdb[4] : 256;
		goto rw;
	case 0x28:			/* READ(10), WRITE(10) */
	case 0x2a:
		lba = ((u32)cdb[2] << 24) | ((u32)cdb[3] << 16) | ((u32)cdb[4] << 8) | cdb[5];
		cnt = ((u32)cdb[7] << 8) | cdb[8];
	rw:
		if (cnt * 512 > (u32)len)
			cnt = (u32)len / 512;
		if (disk_rw(lba, cnt, data, cdb[0] == 0x0a || cdb[0] == 0x2a) < 0) {
			setsense(3, 0x11);	/* MEDIUM ERROR, unrecovered read error */
			st = 2;
		} else
			*n = (long)(cnt * 512);
		break;
	default:
		setsense(5, 0x20);		/* ILLEGAL REQUEST, invalid command */
		st = 2;
	}
	j[J_STATUS] = (u8)st;
	return 0;
}

/*
 * The loader's job runner, for an ACSI or IDE boot: every job on the queue,
 * each finished the way the loader's own bus code finishes it.
 */
void ldrun(u8 *j)
{
	long n;

	L_BUSY = 1;
	while (j) {
		L_CUR = (long)j;
		if (run(j, &n) < 0) {
			l_fail(j, 1);		/* no such target: as a selection timeout */
		} else {
			if (j[J_STATUS] == 2) {
				/* check condition: the sense in the job, as its own
				 * REQUEST SENSE would have left it */
				copy(j + J_SENSE, sense, 18);
				JL(j, J_FLAGS) |= 1;
			} else
				JL(j, J_MOVED) += n;
			JL(j, J_DPTR) = JL(j, J_DADDR) + n;
			JL(j, J_LEFT) = JL(j, J_DLEN) - n;
			JL(j, J_STATE) = 0;
			l_done(j);
		}
		L_CUR = 0;
		j = l_next();
	}
	L_BUSY = 0;
}

/*
 * From the loader's entry, in place of its "subq.l #8,d4; move.l
 * d4,bootcontroller": d4 the TOS device that booted (0-7 ACSI, 8-15
 * SCSI). For SCSI the loader goes on as before; for ACSI the target is
 * the bootcontroller and the job runner becomes ldrun.
 */
void ldboot(long d4)
{
	if (d4 >= 8 && d4 < 16) {	/* SCSI: the loader's own */
		L_BOOTCTRL = d4 - 8;
		bus = 0;
		return;
	}
	if (d4 >= 16) {			/* IDE: from ASVBOOT.PRG */
		bus = BUS_IDE;
		boottarget = (int)(d4 & 1);
		IDE_REG(R_CTL) = 0x02;	/* nIEN: no interrupt */
	} else {
		bus = BUS_ACSI;
		boottarget = (int)(d4 & 7);
	}
	L_BOOTCTRL = boottarget;
	getsize();
	setsense(0, 0);
	/* the runner's first six bytes: jmp ldrun */
	L_RUNJOB[0] = 0x4e;
	L_RUNJOB[1] = 0xf9;
	put32(L_RUNJOB + 2, (u32)ldrun);
	/* the 68030's instruction cache cleared (CACR bit 3) */
	__asm__ volatile("movec %%cacr,%%d0\n\tor.l &8,%%d0\n\tmovec %%d0,%%cacr" : : : "d0");
}

/*
 * In place of the loader's call that fills the kernel's bootargs, just
 * before it starts the kernel: 'ACSI' or 'IDE ' goes in at +48 for such a boot,
 * which nothing else uses, for the kernel's acsi driver (driver-acsi,
 * built in) to move the root there. hd's mapdevice names a SCSI disk
 * from the same target (+28) and slice (+40) first.
 */
void ldargs(void)
{
	l_bootargs();
	if (L_BOOTARGS)			/* cleared otherwise: no stale mark */
		L_BOOTARGS[12] = bus == BUS_ACSI ? 0x41435349 :	/* 'ACSI' */
		    bus == BUS_IDE ? 0x49444520 : 0;			/* 'IDE ' */
}

/* the loader's entry calls this (jsr, 6 bytes, and a nop): every register
 * kept, d4 handed to ldboot. First in the text, at the load address. */
__asm__(
"	.text\n"
"	.globl	ldentry\n"
"ldentry:\n"
"	move.w	&0x2700,%sr\n"		/* as U0boot left it before the patch */
"	movem.l	%d0-%d7/%a0-%a6,-(%sp)\n"
"	move.l	%d4,-(%sp)\n"
"	jsr	ldboot\n"
"	addq.l	&4,%sp\n"
"	movem.l	(%sp)+,%d0-%d7/%a0-%a6\n"
"	subq.l	&8,%d4\n"		/* as the instructions it replaces left it */
"	rts\n");
