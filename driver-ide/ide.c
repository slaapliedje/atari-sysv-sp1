/*
 * ide.c - IDE (ATA) disks for Atari System V, major 48.
 *
 * The interface is the Falcon's: the task file at 0xF00000 (0xFFF00000
 * in the TT's 32-bit space), which is where an IDE adapter for the TT
 * puts it too (Thunder IDE and the like; Hatari's --ide-master).  The
 * TT's own disk drivers know SCSI only, so this is how a CompactFlash
 * card or a disk on such an adapter is reached from Unix.
 *
 *   /dev/dsk/ideUsS     block,     minor U * 16 + S
 *   /dev/rdsk/ideUsS    character, the same, raw
 *
 * U is 0 for the master and 1 for the slave, S the slice 0-f as on the
 * SCSI disks.  Slice f is the whole disk whatever is on it (what pcfs
 * wants for a TOS disk).  Slices 0-e come from the disk's System V label
 * and exist only where there is one: an Atari root sector with a UNX
 * partition, the pdinfo sector one sector into it and the VTOC after
 * that, as ASV's own hd driver lays a disk out.  The label is read when
 * the first slice of a unit is opened.
 *
 * Polled PIO, no interrupt (nIEN is set: where the adapter's interrupt
 * line goes on a TT is the adapter's business).  A request is done there
 * and then in the caller's context, one sector command after another up
 * to 256 sectors; a wait spins briefly and then sleeps a tick at a time.
 * The data register is the drive's 16 lines as they are, as on the
 * Falcon: a drive's own words (IDENTIFY) read right, and a sector's bytes
 * land in the order TOS and every Atari disk image has them (a disk
 * written on a PC is byte-swapped, there as here).
 * 28-bit LBA, or CHS for a drive without LBA.  No ATAPI.
 *
 * The kernel calls a driver with a block side the OLD way (see
 * driver-ub/ub.c, where this was found out the hard way): the device
 * number by value, errors to u.u_error, raw I/O through physck/physio
 * over the u-area.  Where a buffer's data lives is as there too: a cache
 * buffer's address is the kernel's, a raw request's (B_PHYS) is the
 * calling process's and goes through a kernel buffer and
 * copyin/copyout, a page list (B_PAGEIO) is mapped with bp_mapin.
 *
 * A loadable module (sp1 dlm/): the kernel keeps an empty ide driver
 * (master.d "ide", block and character) whose rows this fills.  It loads
 * only where the task file answers and a drive identifies itself.
 */
#include <sys/types.h>
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/errno.h>
#include <sys/uio.h>
#include <sys/cred.h>
#include <sys/file.h>
#include <sys/open.h>
#include <sys/sysmacros.h>
#include <sys/iosystm.h>
#include <sys/cmn_err.h>
#include <sys/kmem.h>
#include <sys/buf.h>
#include <sys/vtoc.h>
#include "ide.h"

/* the u-area fields the old conventions use, by their offsets in this
 * kernel's struct user (sys/user.h does not compile here: see ub.c) */
extern char u[];
#define IDE_UERROR	(*(char *)(u + 0x4d1))
#define IDE_URVAL1	(*(int *)(u + 0x4e4))
#define IDE_UPROCP	(*(char **)(u + 0x4dc))
#define IDE_UCOUNT	(*(unsigned long *)(u + 0x4f0))
#define IDE_UOFFSET	(*(unsigned long *)(u + 0x4f4))

extern void biodone();
extern int physio(), physck(), ioprobe();
extern int copyin(), copyout(), bp_mapin(), bp_mapout();
extern int sleep(), delay();
extern void wakeup();
extern long lbolt;
extern int hertz;

#define IDE_MAJOR	48
#define IDE_BASE	0xFFF00000UL
#define IDE_REG(o)	(*(volatile unsigned char *)(IDE_BASE + (o)))
#define IDE_DATA	(*(volatile unsigned short *)IDE_BASE)
#define R_ERR		0x05	/* read: error; write: features */
#define R_NSECT		0x09
#define R_LBA0		0x0D	/* sector number */
#define R_LBA1		0x11	/* cylinder low */
#define R_LBA2		0x15	/* cylinder high */
#define R_DEVH		0x19
#define R_STAT		0x1D	/* read: status; write: command */
#define R_CTL		0x39	/* read: alternate status; write: control */

#define ST_ERR		0x01
#define ST_DRQ		0x08
#define ST_DF		0x20
#define ST_DRDY		0x40
#define ST_BSY		0x80

#define CMD_READ	0x20
#define CMD_WRITE	0x30
#define CMD_FLUSH	0xE7
#define CMD_IDENTIFY	0xEC

#define IDE_NUNIT	2
#define IDE_UNIT(dev)	(((int)(dev) >> 4) & 0xf)
#define IDE_SLICE(dev)	((int)(dev) & 0xf)
#define IDE_WHOLE	0xf
#define IDE_BOUNCE	(16 * 1024)	/* a raw request's kernel buffer */
#define IDE_SPIN	20000		/* status reads before a wait sleeps */
#define IDE_TMO		(10 * hertz)	/* a command's patience */
/* physck and the block-special read multiply a size by 512 in 32 bits */
#define IDE_MAXBLOCKS	0x3fffffUL	/* 2 GB less a block */

static struct ide_unit {
	int	present;
	int	lba;			/* 28-bit LBA; else CHS */
	int	flush;			/* knows FLUSH CACHE */
	unsigned long blocks;
	unsigned int cyls, heads, secs;
	char	model[41];
	int	labelled;		/* part[] is the disk's VTOC */
	unsigned long unx;		/* where its UNX partition starts */
	struct partition part[V_NUMPAR];
	unsigned char open[V_NUMPAR];	/* per slice, 1 << otyp */
	unsigned long nread, nwritten, nerr;
} ide_unit[IDE_NUNIT];

static int ide_there;		/* the task file answers */
static int ide_busy, ide_wanted;
static char *ide_bounce;
static char *ide_secbuf;	/* one sector, for the label */

static void
ide_lock()
{
	while (ide_busy) {
		ide_wanted = 1;
		sleep((caddr_t)&ide_busy, PRIBIO);
	}
	ide_busy = 1;
}

static void
ide_unlock()
{
	ide_busy = 0;
	if (ide_wanted) {
		ide_wanted = 0;
		wakeup((caddr_t)&ide_busy);
	}
}

/*
 * Wait until (status & mask) == want.  The status, or -1 when the drive
 * did not get there in time.  A short wait is spun; a long one (a disk
 * seeking, or spinning up) sleeps a tick at a time.
 */
static int
ide_wait(mask, want, ticks)
int mask, want, ticks;
{
	int i, st;
	long t0;

	for (i = 0; i < IDE_SPIN; i++) {
		st = IDE_REG(R_STAT);
		if ((st & mask) == want)
			return st;
	}
	for (t0 = lbolt; lbolt - t0 <= ticks; ) {
		delay(1);
		st = IDE_REG(R_STAT);
		if ((st & mask) == want)
			return st;
	}
	return -1;
}

/* the 400 ns a drive may take to raise BSY after a command */
#define IDE_SETTLE()	((void)IDE_REG(R_CTL), (void)IDE_REG(R_CTL), \
			 (void)IDE_REG(R_CTL), (void)IDE_REG(R_CTL))

/* the drive selected and idle; devh is the whole drive/head byte */
static int
ide_select(devh)
int devh;
{
	if (ide_wait(ST_BSY, 0, IDE_TMO) < 0)
		return -1;
	IDE_REG(R_DEVH) = devh;
	IDE_SETTLE();
	return ide_wait(ST_BSY, 0, IDE_TMO) < 0 ? -1 : 0;
}

/* the task file for n sectors at block lba of unit */
static int
ide_setup(unit, lba, n)
int unit;
unsigned long lba, n;
{
	struct ide_unit *d = &ide_unit[unit];

	if (d->lba) {
		if (ide_select(0xE0 | (unit << 4) | (int)((lba >> 24) & 0x0f)) < 0)
			return -1;
		IDE_REG(R_LBA0) = lba;
		IDE_REG(R_LBA1) = lba >> 8;
		IDE_REG(R_LBA2) = lba >> 16;
	} else {
		unsigned long sec = lba % d->secs + 1, t = lba / d->secs;
		unsigned long head = t % d->heads, cyl = t / d->heads;

		if (ide_select(0xA0 | (unit << 4) | (int)head) < 0)
			return -1;
		IDE_REG(R_LBA0) = sec;
		IDE_REG(R_LBA1) = cyl;
		IDE_REG(R_LBA2) = cyl >> 8;
	}
	IDE_REG(R_ERR) = 0;
	IDE_REG(R_NSECT) = n;		/* 256 goes as 0 */
	return 0;
}

/*
 * n sectors (1 to 256) from or to a kernel address.  CHS drives get a
 * sector a command, so no transfer crosses a track.
 */
static int
ide_rw(unit, lba, n, addr, write)
int unit, write;
unsigned long lba, n;
unsigned char *addr;
{
	struct ide_unit *d = &ide_unit[unit];
	register unsigned short *p = (unsigned short *)addr;
	register int i;
	unsigned long k, per = d->lba ? n : 1;
	int st;

	while (n > 0) {
		if (per > n)
			per = n;
		if (ide_setup(unit, lba, per) < 0)
			goto bad;
		IDE_REG(R_STAT) = write ? CMD_WRITE : CMD_READ;
		IDE_SETTLE();
		for (k = 0; k < per; k++) {
			st = ide_wait(ST_BSY | ST_DRQ, ST_DRQ, IDE_TMO);
			if (st < 0 || (st & (ST_ERR | ST_DF)))
				goto bad;
			if (write)
				for (i = 256; --i >= 0; )
					IDE_DATA = *p++;
			else
				for (i = 256; --i >= 0; )
					*p++ = IDE_DATA;
		}
		if (write) {
			st = ide_wait(ST_BSY, 0, IDE_TMO);
			if (st < 0 || (st & (ST_ERR | ST_DF)))
				goto bad;
		}
		lba += per;
		n -= per;
	}
	return 0;
bad:
	d->nerr++;
	return -1;
}

/* IDENTIFY DEVICE: what the unit is, or not there */
static void
ide_identify(unit)
int unit;
{
	struct ide_unit *d = &ide_unit[unit];
	unsigned char *b = (unsigned char *)ide_secbuf;
	unsigned short *p = (unsigned short *)b;
	int i, st;
#define W(n)	((unsigned long)((unsigned short *)b)[n])

	d->present = 0;
	IDE_REG(R_DEVH) = 0xA0 | (unit << 4);
	IDE_SETTLE();
	st = IDE_REG(R_STAT);
	if (st == 0xFF || st == 0x00)		/* nothing drives the bus */
		return;
	if (ide_wait(ST_BSY, 0, 2 * hertz) < 0)
		return;
	IDE_REG(R_CTL) = 0x02;			/* nIEN: no interrupt */
	IDE_REG(R_STAT) = CMD_IDENTIFY;
	IDE_SETTLE();
	st = ide_wait(ST_BSY, 0, 2 * hertz);
	if (st <= 0 || (st & ST_ERR) || !(st & ST_DRQ))	/* ATAPI aborts it */
		return;
	for (i = 0; i < 256; i++)
		*p++ = IDE_DATA;
	(void)IDE_REG(R_STAT);
	d->cyls = W(1);
	d->heads = W(3);
	d->secs = W(6);
	d->lba = (W(49) & 0x0200) != 0;
	d->blocks = d->lba ? (W(60) | (W(61) << 16)) :
	    (unsigned long)d->cyls * d->heads * d->secs;
	d->flush = (W(83) & 0xC000) == 0x4000 && (W(83) & 0x1000);
	for (i = 0; i < 40; i++)		/* text: each word's high byte first */
		d->model[i] = b[54 + i];
	for (i = 40; i > 0 && (d->model[i - 1] == ' ' || d->model[i - 1] == 0); i--)
		;
	d->model[i] = 0;
	if (d->blocks == 0 || (!d->lba && (d->heads == 0 || d->secs == 0)))
		return;
	d->labelled = 0;
	d->present = 1;
#undef W
}

static unsigned long
be32(p)
unsigned char *p;
{
	return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) |
	    ((unsigned long)p[2] << 8) | p[3];
}

/*
 * The unit's System V label: the UNX partition in the Atari root sector,
 * pdinfo a sector into it, the VTOC after that.  Without one the unit
 * has its whole-disk slice only.  Called with the lock held.
 */
static void
ide_label(unit)
int unit;
{
	struct ide_unit *d = &ide_unit[unit];
	unsigned char *b = (unsigned char *)ide_secbuf;
	struct vtoc *v = (struct vtoc *)ide_secbuf;
	unsigned long start = 0;
	int i;

	d->labelled = 0;
	if (ide_rw(unit, 0L, 1L, b, 0) < 0)
		return;
	for (i = 0; i < 4; i++) {
		unsigned char *e = b + 0x1c6 + i * 12;

		if ((e[0] & 1) && e[1] == 'U' && e[2] == 'N' && e[3] == 'X') {
			start = be32(e + 4);
			break;
		}
	}
	if (start == 0 || start + 2 >= d->blocks)
		return;
	if (ide_rw(unit, start + 1, 1L, b, 0) < 0 || be32(b + 4) != VALID_PD)
		return;
	if (ide_rw(unit, start + 2, 1L, b, 0) < 0 || v->v_sanity != VTOC_SANE)
		return;
	for (i = 0; i < V_NUMPAR; i++)
		d->part[i] = v->v_part[i];
	d->unx = start;
	d->labelled = 1;
}

/* a slice's first block and size; 0 when the slice is not there */
static int
ide_extent(dev, startp, sizep)
dev_t dev;
unsigned long *startp, *sizep;
{
	int unit = IDE_UNIT(dev), s = IDE_SLICE(dev);
	struct ide_unit *d;

	if (!ide_there || unit >= IDE_NUNIT || !(d = &ide_unit[unit])->present)
		return 0;
	if (s == IDE_WHOLE) {
		*startp = 0;
		*sizep = d->blocks;
		return 1;
	}
	if (!d->labelled || d->part[s].p_size <= 0 || d->part[s].p_start < 0 ||
	    (unsigned long)d->part[s].p_start >= d->blocks)
		return 0;
	*startp = d->part[s].p_start;
	*sizep = d->part[s].p_size;
	if (*startp + *sizep > d->blocks)
		*sizep = d->blocks - *startp;
	return 1;
}

static int
ide_anyopen(d)
struct ide_unit *d;
{
	int i;

	for (i = 0; i < V_NUMPAR; i++)
		if (d->open[i])
			return 1;
	return 0;
}

/* ARGSUSED */
int
ideopen(dev, flag, otyp)
dev_t dev;
int flag, otyp;
{
	int unit = IDE_UNIT(dev), s = IDE_SLICE(dev);
	struct ide_unit *d;
	unsigned long a, n;

	if (!ide_there || unit >= IDE_NUNIT || !(d = &ide_unit[unit])->present ||
	    otyp < 0 || otyp > 7) {
		IDE_UERROR = ENXIO;
		return 0;
	}
	ide_lock();
	if (!ide_anyopen(d))		/* a new label is seen at the next first open */
		ide_label(unit);
	if (!ide_extent(dev, &a, &n)) {
		ide_unlock();
		IDE_UERROR = ENXIO;
		return 0;
	}
	d->open[s] |= 1 << otyp;
	ide_unlock();
	return 0;
}

/* ARGSUSED */
int
ideclose(dev, flag, otyp)
dev_t dev;
int flag, otyp;
{
	int unit = IDE_UNIT(dev), s = IDE_SLICE(dev);
	struct ide_unit *d;

	if (!ide_there || unit >= IDE_NUNIT || !(d = &ide_unit[unit])->present ||
	    otyp < 0 || otyp > 7)
		return 0;
	ide_lock();
	d->open[s] &= ~(1 << otyp);
	if (!ide_anyopen(d) && d->flush && d->nwritten &&
	    ide_select((d->lba ? 0xE0 : 0xA0) | (unit << 4)) == 0) {
		IDE_REG(R_STAT) = CMD_FLUSH;	/* what the drive still holds */
		IDE_SETTLE();
		(void)ide_wait(ST_BSY, 0, 30 * hertz);
	}
	ide_unlock();
	return 0;
}

static void
ide_fail(bp, err)
struct buf *bp;
int err;
{
	bp->b_error = err;
	bp->b_flags |= B_ERROR;
	bp->b_resid = bp->b_bcount;
	biodone(bp);
}

void
idestrategy(bp)
struct buf *bp;
{
	int unit = IDE_UNIT(bp->b_dev);
	struct ide_unit *d;
	unsigned long start, size, blk, n, done, chunk, max;
	unsigned char *addr;
	int write = (bp->b_flags & B_READ) == 0;
	int mapped = 0, bad = 0;

	bp->b_resid = bp->b_bcount;
	if (!ide_extent(bp->b_dev, &start, &size)) {
		ide_fail(bp, ENXIO);
		return;
	}
	d = &ide_unit[unit];
	if (bp->b_bcount % DEV_BSIZE != 0 || bp->b_blkno < 0) {
		ide_fail(bp, EINVAL);
		return;
	}
	if ((bp->b_flags & B_PHYS) && bp->b_proc != (struct proc *)IDE_UPROCP) {
		ide_fail(bp, EIO);	/* another process's pages: not reachable */
		return;
	}
	blk = bp->b_blkno;
	n = bp->b_bcount / DEV_BSIZE;
	if (blk >= size) {
		biodone(bp);		/* at the end: nothing transferred */
		return;
	}
	if (blk + n > size)
		n = size - blk;
	if (bp->b_flags & B_PAGEIO) {
		bp_mapin(bp);
		mapped = 1;
	}
	addr = (unsigned char *)bp->b_un.b_addr;
	max = (bp->b_flags & B_PHYS) ? IDE_BOUNCE / DEV_BSIZE : 256;
	ide_lock();
	for (done = 0; done < n && !bad; done += chunk) {
		unsigned long len;

		chunk = n - done;
		if (chunk > max)
			chunk = max;
		len = chunk * DEV_BSIZE;
		if ((bp->b_flags & B_PHYS) == 0)
			bad = ide_rw(unit, start + blk + done, chunk, addr, write) < 0;
		else if (write)
			bad = copyin((caddr_t)addr, ide_bounce, len) ||
			    ide_rw(unit, start + blk + done, chunk, (unsigned char *)ide_bounce, 1) < 0;
		else
			bad = ide_rw(unit, start + blk + done, chunk, (unsigned char *)ide_bounce, 0) < 0 ||
			    copyout(ide_bounce, (caddr_t)addr, len);
		if (bad)
			break;
		addr += len;
	}
	if (write)
		d->nwritten += done;
	else
		d->nread += done;
	ide_unlock();
	if (mapped)
		bp_mapout(bp);
	bp->b_resid = bp->b_bcount - done * DEV_BSIZE;
	if (done < n) {
		bp->b_error = EIO;
		bp->b_flags |= B_ERROR;
	}
	biodone(bp);
}

static daddr_t
ide_nblocks(dev)
dev_t dev;
{
	unsigned long a, n;

	if (!ide_extent(dev, &a, &n))
		return 0;
	return n > IDE_MAXBLOCKS ? IDE_MAXBLOCKS : n;
}

/*
 * The raw device: the request is in u.u_base/u_count/u_offset (the
 * kernel's gateway, gen_read, put it there, and makes the caller's
 * count from what u.u_count is afterwards).  The request is kept inside
 * the slice here and not by physck, which shortens u.u_count for good:
 * the part cut off would count as transferred.
 */
static void
ide_rawio(dev, rw)
dev_t dev;
int rw;
{
	unsigned long limit = (unsigned long)ide_nblocks(dev) * DEV_BSIZE;
	unsigned long off = IDE_UOFFSET, over = 0;

	if (limit == 0) {
		IDE_UERROR = ENXIO;
		return;
	}
	if (off >= limit) {		/* at the end: nothing; past it: no */
		if (off > limit || rw == B_WRITE)
			IDE_UERROR = ENXIO;
		return;
	}
	if (IDE_UCOUNT > limit - off) {
		over = IDE_UCOUNT - (limit - off);
		IDE_UCOUNT -= over;
	}
	physio(idestrategy, (struct buf *)0, dev, rw);
	IDE_UCOUNT += over;
}

int
ideread(dev)
dev_t dev;
{
	ide_rawio(dev, B_READ);
	return 0;
}

int
idewrite(dev)
dev_t dev;
{
	ide_rawio(dev, B_WRITE);
	return 0;
}

/* IDEIOC_INFO: what the unit is, for idestat */
/* ARGSUSED */
int
ideioctl(dev, cmd, arg, mode)
dev_t dev;
int cmd, mode;
caddr_t arg;
{
	int unit = IDE_UNIT(dev), i;
	struct ide_unit *d;
	struct ide_info inf;

	if (!ide_there || unit >= IDE_NUNIT || !(d = &ide_unit[unit])->present) {
		IDE_UERROR = ENXIO;
		return 0;
	}
	if (cmd != IDEIOC_INFO) {
		IDE_UERROR = EINVAL;
		return 0;
	}
	bzero((caddr_t)&inf, sizeof inf);
	inf.blocks = d->blocks;
	inf.lba = d->lba;
	inf.cyls = d->cyls;
	inf.heads = d->heads;
	inf.secs = d->secs;
	inf.labelled = d->labelled;
	inf.unx = d->unx;
	inf.nread = d->nread;
	inf.nwritten = d->nwritten;
	inf.nerr = d->nerr;
	for (i = 0; i < 40 && d->model[i]; i++)
		inf.model[i] = d->model[i];
	for (i = 0; i < V_NUMPAR; i++) {
		inf.start[i] = d->labelled ? d->part[i].p_start : 0;
		inf.size[i] = d->labelled ? d->part[i].p_size : 0;
		inf.tag[i] = d->labelled ? d->part[i].p_tag : 0;
	}
	if (copyout((caddr_t)&inf, arg, sizeof inf))
		IDE_UERROR = EFAULT;
	return 0;
}

int
ideprint(dev, str)
dev_t dev;
char *str;
{
	cmn_err(CE_NOTE, "ide%ds%x: %s\n", IDE_UNIT(dev), IDE_SLICE(dev), str);
	return 0;
}

/* for swap: the size in 512-byte blocks, -1 when the slice is not there */
int
idesize(dev)
dev_t dev;
{
	daddr_t n = ide_nblocks(dev);

	return n ? (int)n : -1;
}

/*
 * Is there an interface, and what is on it.  The task file is tried
 * through ioprobe() first: a TT without an adapter bus-errors there.
 * 0 when at least one drive identified itself.
 */
static int
ide_probe()
{
	int v, unit, found = 0;

	if (ioprobe(IOP_READ | IOP_BYTE, (caddr_t)(IDE_BASE + R_STAT), &v) ||
	    ioprobe(IOP_READ | IOP_BYTE, (caddr_t)(IDE_BASE + R_CTL), &v) ||
	    ioprobe(IOP_READ | IOP_BYTE, (caddr_t)(IDE_BASE + R_DEVH), &v))
		return -1;
	ide_there = 1;
	for (unit = 0; unit < IDE_NUNIT; unit++) {
		struct ide_unit *d = &ide_unit[unit];

		ide_identify(unit);
		if (!d->present)
			continue;
		found++;
		cmn_err(CE_CONT, "ide%d: %s, %d MB%s\n", unit, d->model,
		    (int)(d->blocks >> 11), d->lba ? "" : " (CHS)");
		ide_label(unit);	/* idesize is asked before the first open */
	}
	if (ide_unit[0].present)	/* leave the master selected */
		IDE_REG(R_DEVH) = (ide_unit[0].lba ? 0xE0 : 0xA0);
	if (!found)
		ide_there = 0;
	return found ? 0 : -1;
}

#ifdef IDE_STATIC
/*
 * Built into the kernel (sp1 bootdev/, the patcher's diskboot) in place
 * of the empty driver: it probes at io_start and, when the boot loader
 * says the system came from an IDE disk (bootdev/ldacsi.c: 'IDE ' at
 * bootargs+48, the unit at +28, the slice at +40), moves the root there
 * and points swapconf's /dev/swap path at the disk's swap slice, as
 * driver-acsi does for ACSI.
 */
#define IDE_BOOTARGS	((unsigned long *)0x400)
#define IDE_BA_MAGIC	0xBA287EC0
#define IDE_BA_MARK	0x49444520	/* 'IDE ' */

extern dev_t	rootdev;
extern char	swapfile[];		/* swapconf's: fs type (16), then the path */

void
idestart()
{
	unsigned long *ba = IDE_BOOTARGS;
	int unit, slice;

	ide_secbuf = (char *)kmem_alloc(DEV_BSIZE, KM_NOSLEEP);
	ide_bounce = (char *)kmem_alloc(IDE_BOUNCE, KM_NOSLEEP);
	if (ide_secbuf == (char *)0 || ide_bounce == (char *)0 || ide_probe() < 0)
		return;
	if (ba[13] != IDE_BA_MAGIC || ba[12] != IDE_BA_MARK)
		return;
	unit = (int)(ba[7] & 1);
	slice = (int)(ba[10] & 0xf);
	if (!ide_unit[unit].present) {
		cmn_err(CE_CONT, "ide: booted from ide%d, which does not answer\n", unit);
		return;
	}
	rootdev = makedevice(IDE_MAJOR, (unit << 4) | slice);
	cmn_err(CE_CONT, "ide: root on ide%ds%x\n", unit, slice);
	for (slice = 0; slice < V_NUMPAR; slice++)
		if (ide_unit[unit].part[slice].p_tag == V_SWAP &&
		    ide_unit[unit].part[slice].p_size > 0) {
			static char path[] = "/dev/dsk/ide0s0";

			path[12] = '0' + unit;
			path[14] = "0123456789abcdef"[slice];
			strcpy(swapfile + 16, path);
			cmn_err(CE_CONT, "ide: swap on %s\n", path);
			return;
		}
	cmn_err(CE_CONT, "ide: no swap slice on ide%d\n", unit);
}

#else /* a loadable module */

#include <sys/conf.h>
#include "sys/moddefs.h"

extern int nulldev(), nodev();

static int ide_load(), ide_unload();
static struct cdevsw ide_csw_was;
static struct bdevsw ide_bsw_was;
static int (*ide_size_was)();
static int ide_row = -1;

MOD_MISC_WRAPPER(ide, ide_load, ide_unload, "IDE disks at 0xF00000 (ide)");

static int
ide_load()
{
	int r = (int)(unsigned char)MAJOR[IDE_MAJOR], s;

	/* the empty driver's rows, and nothing else's */
	if (r >= cdevcnt || r >= bdevcnt || shadowcsw[r].d_open != nulldev ||
	    shadowcsw[r].d_ioctl != nodev)
		return EEXIST;
	ide_secbuf = (char *)kmem_alloc(DEV_BSIZE, KM_SLEEP);
	ide_bounce = (char *)kmem_alloc(IDE_BOUNCE, KM_SLEEP);
	if (ide_secbuf == (char *)0 || ide_bounce == (char *)0 || ide_probe() < 0) {
		if (ide_secbuf != (char *)0)
			kmem_free((caddr_t)ide_secbuf, DEV_BSIZE);
		if (ide_bounce != (char *)0)
			kmem_free((caddr_t)ide_bounce, IDE_BOUNCE);
		return ENXIO;
	}
	ide_csw_was = shadowcsw[r];
	ide_bsw_was = shadowbsw[r];
	s = splhi();
	shadowcsw[r].d_open = ideopen;
	shadowcsw[r].d_close = ideclose;
	shadowcsw[r].d_read = ideread;
	shadowcsw[r].d_write = idewrite;
	shadowcsw[r].d_ioctl = ideioctl;
	shadowbsw[r].d_open = ideopen;
	shadowbsw[r].d_close = ideclose;
	shadowbsw[r].d_strategy = (void (*)())idestrategy;
	shadowbsw[r].d_print = ideprint;
	shadowbsw[r].d_size = idesize;
	/* the size of a block device is asked of bdevsw itself (no gateway
	 * there): without it a read of /dev/dsk/ideUsS runs past the slice */
	ide_size_was = bdevsw[r].d_size;
	bdevsw[r].d_size = idesize;
	ide_row = r;
	splx(s);
	return 0;
}

static int
ide_unload()
{
	int unit, s;

	for (unit = 0; unit < IDE_NUNIT; unit++)
		if (ide_anyopen(&ide_unit[unit]))
			return EBUSY;
	s = splhi();
	shadowcsw[ide_row] = ide_csw_was;
	shadowbsw[ide_row] = ide_bsw_was;
	bdevsw[ide_row].d_size = ide_size_was;
	splx(s);
	ide_there = 0;
	kmem_free((caddr_t)ide_secbuf, DEV_BSIZE);
	kmem_free((caddr_t)ide_bounce, IDE_BOUNCE);
	return 0;
}

#endif /* IDE_STATIC */
