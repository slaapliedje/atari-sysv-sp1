/*
 * acsi.c - disks on the ACSI port for Atari System V, major 49.
 *
 * The TT has the ST's ACSI port as well as SCSI, and ASV's own disk
 * driver knows SCSI only.  This reaches a disk there (an ACSI hard disk,
 * an SD-card adapter, Hatari's --acsi):
 *
 *   /dev/dsk/acsiTsS    block,     minor T * 16 + S
 *   /dev/rdsk/acsiTsS   character, the same, raw
 *
 * T is the ACSI target 0-7, S the slice 0-f as on the SCSI disks.  Slice
 * f is the whole disk whatever is on it (what pcfs wants for a TOS
 * disk); slices 0-e come from the disk's System V label and exist only
 * where there is one, as in driver-ide/ide.c, whose label, slice and
 * raw-device code this shares.
 *
 * The port is the ST DMA chip (0xFFFF8604 data, 8606 mode, 8609/0B/0D the
 * DMA address) and one interrupt line, the ST MFP's GPIP bit 5, which is
 * polled here.  A command is six bytes handed over one at a time, the
 * target in the top three bits of the first; the data moves by DMA,
 * which reaches ST-RAM only, so every transfer goes through a 16 KB
 * buffer there (set aside at boot by the module loader, dlm_stram_take)
 * and is copied to or from where the request's data lives.  Blocks
 * beyond the first 1 GB need a 10-byte command, sent the ICD way (0x1F
 * in the first byte, then the SCSI command): adapters and disks that
 * know it are reached in full, others up to 1 GB.
 *
 * The DMA chip and the interrupt line are the floppy's too.  While a
 * command runs here the MFP's interrupt for that line is switched off,
 * so the floppy driver's handler does not answer for it; a floppy
 * transfer under way at that moment would be spoilt.  Do not use the
 * floppy and an ACSI disk at the same time.
 *
 * No data-in commands shorter than a sector are used (INQUIRY, READ
 * CAPACITY): the DMA chip moves 16 bytes at a time and the tail of a
 * short answer stays in its FIFO.  So a target is found with TEST UNIT
 * READY and by reading its first sector, and its size is what its Atari
 * root sector says (hd_siz), the end of its last partition, or else
 * unknown, when the first 2 GB are offered and the disk refuses what it
 * does not have.
 *
 * The kernel calls a driver with a block side the old way: see
 * driver-ub/ub.c and driver-ide/ide.c.  A loadable module (sp1 dlm/)
 * filling the rows of an empty acsi driver in the kernel; it loads only
 * where a target answers.  Built with -DACSI_STATIC it is a driver in
 * the kernel itself, which can hold the root (sp1 bootdev/).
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
#include "acsi.h"

/* the u-area fields the old conventions use (see ub.c) */
extern char u[];
#define ACSI_UERROR	(*(char *)(u + 0x4d1))
#define ACSI_UPROCP	(*(char **)(u + 0x4dc))
#define ACSI_UCOUNT	(*(unsigned long *)(u + 0x4f0))
#define ACSI_UOFFSET	(*(unsigned long *)(u + 0x4f4))

extern void biodone();
extern int physio();
extern int copyin(), copyout(), bp_mapin(), bp_mapout();
extern int sleep(), delay(), splhi(), splx();
extern void wakeup();
extern caddr_t dlm_stram_take();
extern void dlm_stram_give();
extern long kvtophys();
extern long lbolt;
extern int hertz;

#define ACSI_MAJOR	49
#define DMA_DATA	(*(volatile unsigned short *)0xFFFF8604UL)
#define DMA_MODE	(*(volatile unsigned short *)0xFFFF8606UL)
#define DMA_BOTH	(*(volatile unsigned long *)0xFFFF8604UL)	/* data, then mode */
#define DMA_HIGH	(*(volatile unsigned char *)0xFFFF8609UL)
#define DMA_MID		(*(volatile unsigned char *)0xFFFF860BUL)
#define DMA_LOW		(*(volatile unsigned char *)0xFFFF860DUL)
#define MFP_GPIP	(*(volatile unsigned char *)0xFFFFFA01UL)
#define MFP_IERB	(*(volatile unsigned char *)0xFFFFFA09UL)
#define MFP_IPRB	(*(volatile unsigned char *)0xFFFFFA0DUL)
#define MFP_HDC		0x80		/* IERB/IPRB: the FDC/HDC line */
#define ACSI_IRQ()	((MFP_GPIP & 0x20) == 0)

#define ACSI_NUNIT	8
#define ACSI_UNIT(dev)	(((int)(dev) >> 4) & 0x7)
#define ACSI_SLICE(dev)	((int)(dev) & 0xf)
#define ACSI_WHOLE	0xf
#define ACSI_BUF	0x4000		/* the ST-RAM buffer: 32 sectors */
#define ACSI_SPIN	20000
#define ACSI_BYTE_TMO	5		/* ticks for a command byte to be taken */
#define ACSI_TMO	(10 * hertz)	/* a command done */
#define ACSI_MAXBLOCKS	0x3fffffUL	/* 2 GB less a block */
#define ACSI_6MAX	0x200000UL	/* blocks a 6-byte command reaches */

static struct acsi_unit {
	int	present;
	int	sized;			/* blocks is the disk's, not the offer */
	unsigned long blocks;
	int	labelled;
	unsigned long unx;
	struct partition part[V_NUMPAR];
	unsigned char open[V_NUMPAR];
	unsigned long nread, nwritten, nerr;
} acsi_unit[ACSI_NUNIT];

static int acsi_there;
static int acsi_busy, acsi_wanted;
static char *acsi_buf;			/* in ST-RAM */
static unsigned long acsi_phys;
#define acsi_secbuf	acsi_buf	/* the label is read into it too */
#define acsi_bounce	acsi_buf

static void
acsi_lock()
{
	while (acsi_busy) {
		acsi_wanted = 1;
		sleep((caddr_t)&acsi_busy, PRIBIO);
	}
	acsi_busy = 1;
}

static void
acsi_unlock()
{
	acsi_busy = 0;
	if (acsi_wanted) {
		acsi_wanted = 0;
		wakeup((caddr_t)&acsi_busy);
	}
}

/* the interrupt line down, or -1 after ticks: spun first, then slept */
static int
acsi_irq(ticks)
int ticks;
{
	int i;
	long t0;

	for (i = 0; i < ACSI_SPIN; i++)
		if (ACSI_IRQ())
			return 0;
	for (t0 = lbolt; lbolt - t0 <= ticks; ) {
		delay(1);
		if (ACSI_IRQ())
			return 0;
	}
	return -1;
}

/*
 * One command: cdb[0..len-1] (6 bytes, or 10 or 12 sent the ICD way) to
 * target, nsec sectors of data in or out of the ST-RAM buffer (0: none).
 * The status byte, or -1 when the target did not take a byte or never
 * finished.  The floppy's interrupt is off for the duration.
 */
static int
acsi_cmd(target, cdb, len, nsec, write)
int target, len, nsec, write;
unsigned char *cdb;
{
	unsigned char b[13];
	int n = 0, i, st = -1, s;
	unsigned char ier;
	unsigned long wr = write ? 0x100 : 0;

	if (len == 6)
		b[n++] = (target << 5) | (cdb[0] & 0x1f);
	else
		b[n++] = (target << 5) | 0x1f;		/* ICD: the SCSI command follows */
	for (i = len == 6 ? 1 : 0; i < len; i++)
		b[n++] = cdb[i];

	s = splhi();
	ier = MFP_IERB;
	MFP_IERB = ier & ~MFP_HDC;
	splx(s);

	/* the DMA address, the direction toggled to empty the FIFO, the count */
	DMA_LOW = acsi_phys;
	DMA_MID = acsi_phys >> 8;
	DMA_HIGH = acsi_phys >> 16;
	DMA_MODE = wr ^ 0x190;
	DMA_MODE = wr | 0x090;
	DMA_DATA = nsec;
	/* the command: the first byte with A0 low, the rest with it high */
	DMA_MODE = wr | 0x088;
	DMA_BOTH = ((unsigned long)b[0] << 16) | wr | 0x08a;
	for (i = 1; i < n - 1; i++) {
		if (acsi_irq(ACSI_BYTE_TMO) < 0)
			goto out;
		DMA_BOTH = ((unsigned long)b[i] << 16) | wr | 0x08a;
	}
	if (acsi_irq(ACSI_BYTE_TMO) < 0)
		goto out;
	/* the last byte starts it: with data, the DMA is switched in */
	DMA_BOTH = ((unsigned long)b[n - 1] << 16) | wr | (nsec ? 0x000 : 0x08a);
	if (acsi_irq(ACSI_TMO) < 0)
		goto out;
	DMA_MODE = wr | 0x08a;
	st = DMA_DATA & 0xff;
out:
	DMA_MODE = 0x080;			/* the chip back to the floppy */
	s = splhi();
	MFP_IPRB = (unsigned char)~MFP_HDC & 0xff;			/* what the line left pending */
	MFP_IERB = (MFP_IERB & ~MFP_HDC) | (ier & MFP_HDC);
	splx(s);
	return st;
}

/* n sectors (up to ACSI_BUF / 512) between the disk and the ST-RAM buffer */
static int
acsi_xfer(unit, lba, n, write)
int unit, write;
unsigned long lba, n;
{
	unsigned char c[10];
	int st;

	if (lba + n <= ACSI_6MAX) {
		c[0] = write ? 0x0a : 0x08;
		c[1] = (lba >> 16) & 0x1f;
		c[2] = lba >> 8;
		c[3] = lba;
		c[4] = n;
		c[5] = 0;
		st = acsi_cmd(unit, c, 6, (int)n, write);
	} else {
		c[0] = write ? 0x2a : 0x28;
		c[1] = 0;
		c[2] = lba >> 24;
		c[3] = lba >> 16;
		c[4] = lba >> 8;
		c[5] = lba;
		c[6] = 0;
		c[7] = n >> 8;
		c[8] = n;
		c[9] = 0;
		st = acsi_cmd(unit, c, 10, (int)n, write);
	}
	if (st != 0) {
		acsi_unit[unit].nerr++;
		return -1;
	}
	return 0;
}

/* n sectors from or to a kernel address, through the buffer */
static int
acsi_rw(unit, lba, n, addr, write)
int unit, write;
unsigned long lba, n;
unsigned char *addr;
{
	unsigned long chunk;

	while (n > 0) {
		chunk = n > ACSI_BUF / DEV_BSIZE ? ACSI_BUF / DEV_BSIZE : n;
		if (addr != (unsigned char *)acsi_buf && write)
			bcopy((caddr_t)addr, acsi_buf, chunk * DEV_BSIZE);
		if (acsi_xfer(unit, lba, chunk, write) < 0)
			return -1;
		if (addr != (unsigned char *)acsi_buf && !write)
			bcopy(acsi_buf, (caddr_t)addr, chunk * DEV_BSIZE);
		addr += chunk * DEV_BSIZE;
		lba += chunk;
		n -= chunk;
	}
	return 0;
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
acsi_label(unit)
int unit;
{
	struct acsi_unit *d = &acsi_unit[unit];
	unsigned char *b = (unsigned char *)acsi_secbuf;
	struct vtoc *v = (struct vtoc *)acsi_secbuf;
	unsigned long start = 0;
	int i;

	d->labelled = 0;
	if (acsi_rw(unit, 0L, 1L, b, 0) < 0)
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
	if (acsi_rw(unit, start + 1, 1L, b, 0) < 0 || be32(b + 4) != VALID_PD)
		return;
	if (acsi_rw(unit, start + 2, 1L, b, 0) < 0 || v->v_sanity != VTOC_SANE)
		return;
	for (i = 0; i < V_NUMPAR; i++)
		d->part[i] = v->v_part[i];
	d->unx = start;
	d->labelled = 1;
}

/* a slice's first block and size; 0 when the slice is not there */
static int
acsi_extent(dev, startp, sizep)
dev_t dev;
unsigned long *startp, *sizep;
{
	int unit = ACSI_UNIT(dev), s = ACSI_SLICE(dev);
	struct acsi_unit *d;

	if (!acsi_there || unit >= ACSI_NUNIT || !(d = &acsi_unit[unit])->present)
		return 0;
	if (s == ACSI_WHOLE) {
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
acsi_anyopen(d)
struct acsi_unit *d;
{
	int i;

	for (i = 0; i < V_NUMPAR; i++)
		if (d->open[i])
			return 1;
	return 0;
}

/* ARGSUSED */
int
acsiopen(dev, flag, otyp)
dev_t dev;
int flag, otyp;
{
	int unit = ACSI_UNIT(dev), s = ACSI_SLICE(dev);
	struct acsi_unit *d;
	unsigned long a, n;

	if (!acsi_there || unit >= ACSI_NUNIT || !(d = &acsi_unit[unit])->present ||
	    otyp < 0 || otyp > 7) {
		ACSI_UERROR = ENXIO;
		return 0;
	}
	acsi_lock();
	if (!acsi_anyopen(d))		/* a new label is seen at the next first open */
		acsi_label(unit);
	if (!acsi_extent(dev, &a, &n)) {
		acsi_unlock();
		ACSI_UERROR = ENXIO;
		return 0;
	}
	d->open[s] |= 1 << otyp;
	acsi_unlock();
	return 0;
}

/* ARGSUSED */
int
acsiclose(dev, flag, otyp)
dev_t dev;
int flag, otyp;
{
	int unit = ACSI_UNIT(dev), s = ACSI_SLICE(dev);
	struct acsi_unit *d;

	if (!acsi_there || unit >= ACSI_NUNIT || !(d = &acsi_unit[unit])->present ||
	    otyp < 0 || otyp > 7)
		return 0;
	acsi_lock();
	d->open[s] &= ~(1 << otyp);
	acsi_unlock();
	return 0;
}

static void
acsi_fail(bp, err)
struct buf *bp;
int err;
{
	bp->b_error = err;
	bp->b_flags |= B_ERROR;
	bp->b_resid = bp->b_bcount;
	biodone(bp);
}

void
acsistrategy(bp)
struct buf *bp;
{
	int unit = ACSI_UNIT(bp->b_dev);
	struct acsi_unit *d;
	unsigned long start, size, blk, n, done, chunk, max;
	unsigned char *addr;
	int write = (bp->b_flags & B_READ) == 0;
	int mapped = 0, bad = 0;

	bp->b_resid = bp->b_bcount;
	if (!acsi_extent(bp->b_dev, &start, &size)) {
		acsi_fail(bp, ENXIO);
		return;
	}
	d = &acsi_unit[unit];
	if (bp->b_bcount % DEV_BSIZE != 0 || bp->b_blkno < 0) {
		acsi_fail(bp, EINVAL);
		return;
	}
	if ((bp->b_flags & B_PHYS) && bp->b_proc != (struct proc *)ACSI_UPROCP) {
		acsi_fail(bp, EIO);	/* another process's pages: not reachable */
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
	max = ACSI_BUF / DEV_BSIZE;
	acsi_lock();
	for (done = 0; done < n && !bad; done += chunk) {
		unsigned long len;

		chunk = n - done;
		if (chunk > max)
			chunk = max;
		len = chunk * DEV_BSIZE;
		if ((bp->b_flags & B_PHYS) == 0)
			bad = acsi_rw(unit, start + blk + done, chunk, addr, write) < 0;
		else if (write)
			bad = copyin((caddr_t)addr, acsi_buf, len) ||
			    acsi_xfer(unit, start + blk + done, chunk, 1) < 0;
		else
			bad = acsi_xfer(unit, start + blk + done, chunk, 0) < 0 ||
			    copyout(acsi_buf, (caddr_t)addr, len);
		if (bad)
			break;
		addr += len;
	}
	if (write)
		d->nwritten += done;
	else
		d->nread += done;
	acsi_unlock();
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
acsi_nblocks(dev)
dev_t dev;
{
	unsigned long a, n;

	if (!acsi_extent(dev, &a, &n))
		return 0;
	return n > ACSI_MAXBLOCKS ? ACSI_MAXBLOCKS : n;
}

/*
 * The raw device: the request is in u.u_base/u_count/u_offset (the
 * kernel's gateway, gen_read, put it there, and makes the caller's
 * count from what u.u_count is afterwards).  The request is kept inside
 * the slice here and not by physck, which shortens u.u_count for good:
 * the part cut off would count as transferred.
 */
static void
acsi_rawio(dev, rw)
dev_t dev;
int rw;
{
	unsigned long limit = (unsigned long)acsi_nblocks(dev) * DEV_BSIZE;
	unsigned long off = ACSI_UOFFSET, over = 0;

	if (limit == 0) {
		ACSI_UERROR = ENXIO;
		return;
	}
	if (off >= limit) {		/* at the end: nothing; past it: no */
		if (off > limit || rw == B_WRITE)
			ACSI_UERROR = ENXIO;
		return;
	}
	if (ACSI_UCOUNT > limit - off) {
		over = ACSI_UCOUNT - (limit - off);
		ACSI_UCOUNT -= over;
	}
	physio(acsistrategy, (struct buf *)0, dev, rw);
	ACSI_UCOUNT += over;
}

int
acsiread(dev)
dev_t dev;
{
	acsi_rawio(dev, B_READ);
	return 0;
}

int
acsiwrite(dev)
dev_t dev;
{
	acsi_rawio(dev, B_WRITE);
	return 0;
}

/* ACSIIOC_INFO: what the unit is, for acsistat */
/* ARGSUSED */
int
acsiioctl(dev, cmd, arg, mode)
dev_t dev;
int cmd, mode;
caddr_t arg;
{
	int unit = ACSI_UNIT(dev), i;
	struct acsi_unit *d;
	struct acsi_info inf;

	if (!acsi_there || unit >= ACSI_NUNIT || !(d = &acsi_unit[unit])->present) {
		ACSI_UERROR = ENXIO;
		return 0;
	}
	if (cmd != ACSIIOC_INFO) {
		ACSI_UERROR = EINVAL;
		return 0;
	}
	bzero((caddr_t)&inf, sizeof inf);
	inf.blocks = d->blocks;
	inf.sized = d->sized;
	inf.labelled = d->labelled;
	inf.unx = d->unx;
	inf.nread = d->nread;
	inf.nwritten = d->nwritten;
	inf.nerr = d->nerr;
	for (i = 0; i < V_NUMPAR; i++) {
		inf.start[i] = d->labelled ? d->part[i].p_start : 0;
		inf.size[i] = d->labelled ? d->part[i].p_size : 0;
		inf.tag[i] = d->labelled ? d->part[i].p_tag : 0;
	}
	if (copyout((caddr_t)&inf, arg, sizeof inf))
		ACSI_UERROR = EFAULT;
	return 0;
}

int
acsiprint(dev, str)
dev_t dev;
char *str;
{
	cmn_err(CE_NOTE, "acsi%ds%x: %s\n", ACSI_UNIT(dev), ACSI_SLICE(dev), str);
	return 0;
}

/* for swap: the size in 512-byte blocks, -1 when the slice is not there */
int
acsisize(dev)
dev_t dev;
{
	daddr_t n = acsi_nblocks(dev);

	return n ? (int)n : -1;
}

static int
acsi_idch(c)
int c;
{
	return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

/*
 * Which targets are there: TEST UNIT READY (again after a unit
 * attention), then the first sector read, whose Atari root sector or PC
 * partition table gives the size.  0 when at least one disk was found.
 */
static int
acsi_probe()
{
	static unsigned char tur[6];
	int unit, i, st, found = 0;

	acsi_there = 1;
	for (unit = 0; unit < ACSI_NUNIT; unit++) {
		struct acsi_unit *d = &acsi_unit[unit];
		unsigned char *b = (unsigned char *)acsi_buf;
		unsigned long end = 0, n;

		d->present = 0;
		for (i = 0, st = -1; i < 3 && st != 0; i++)
			if ((st = acsi_cmd(unit, tur, 6, 0, 0)) < 0)
				break;
		if (st != 0)
			continue;
		if (acsi_xfer(unit, 0L, 1L, 0) < 0)
			continue;
		/* the Atari root sector's hd_siz and partitions, or a PC table's */
		n = be32(b + 0x1c2);
		for (i = 0; i < 4; i++) {
			unsigned char *e = b + 0x1c6 + i * 12;

			/* a real entry: its flag set and three letters or digits
			 * for an id (a PC table's bytes lie over these too) */
			if ((e[0] & 1) && acsi_idch(e[1]) && acsi_idch(e[2]) && acsi_idch(e[3]) &&
			    be32(e + 4) + be32(e + 8) > end)
				end = be32(e + 4) + be32(e + 8);
		}
		if (end == 0 && b[510] == 0x55 && b[511] == 0xaa) {
			n = 0;
			for (i = 0; i < 4; i++) {
				unsigned char *e = b + 0x1be + i * 16;
				unsigned long st0 = e[8] | (e[9] << 8) | (e[10] << 16) | ((unsigned long)e[11] << 24);
				unsigned long sz = e[12] | (e[13] << 8) | (e[14] << 16) | ((unsigned long)e[15] << 24);

				if (e[4] != 0 && st0 + sz > end)
					end = st0 + sz;
			}
		}
		if (end == 0)
			n = 0;			/* no table: hd_siz is not one either */
		if (n < end)
			n = end;
		d->sized = n != 0;
		d->blocks = n ? n : ACSI_MAXBLOCKS;
		d->labelled = 0;
		d->present = 1;
		acsi_label(unit);
		found++;
		if (d->sized)
			cmn_err(CE_CONT, "acsi%d: disk, %d MB\n", unit, (int)(d->blocks >> 11));
		else
			cmn_err(CE_CONT, "acsi%d: disk, size not known (no partition table)\n", unit);
	}
	if (!found)
		acsi_there = 0;
	return found ? 0 : -1;
}

#ifdef ACSI_STATIC
/*
 * Built into the kernel (sp1 bootdev/, the patcher's acsiboot) in place
 * of the empty driver: the buffer is taken from ST-RAM at io_start,
 * while it is still free, the targets are probed, and when the boot
 * loader says the system came from an ACSI disk (bootdev/ldacsi.c:
 * 'ACSI' at bootargs+48, the target at +28, the slice at +40) the root
 * is moved there; hd's mapdevice, asked first, had named a SCSI disk.
 * io_start runs after the clock is started and before the root mount.
 */
#define ACSI_ST_RAM	0x40000000	/* iomem_alloc's attribute: ST-RAM */
#define ACSI_ST_TOP	0x1000000	/* the DMA chip's 24 address bits */
#define ACSI_BOOTARGS	((unsigned long *)0x400)
#define ACSI_BA_MAGIC	0xBA287EC0
#define ACSI_BA_MARK	0x41435349	/* 'ACSI' */

extern caddr_t	iomem_alloc();
extern dev_t	rootdev;
extern char	swapfile[];		/* swapconf's: fs type (16), then the path */
#define ACSI_SWAPPATH	(swapfile + 16)

void
acsistart()
{
	unsigned long *ba = ACSI_BOOTARGS;
	int unit, slice;

	acsi_buf = (char *)iomem_alloc(ACSI_BUF, ACSI_ST_RAM);
	if (acsi_buf == (char *)0 ||
	    (unsigned long)kvtophys(acsi_buf) + ACSI_BUF > ACSI_ST_TOP) {
		cmn_err(CE_CONT, "acsi: no ST-RAM for its buffer\n");
		return;
	}
	acsi_phys = (unsigned long)kvtophys(acsi_buf);
	if (acsi_probe() < 0)
		return;
	if (ba[13] != ACSI_BA_MAGIC || ba[12] != ACSI_BA_MARK)
		return;
	unit = (int)(ba[7] & 7);
	slice = (int)(ba[10] & 0xf);
	if (!acsi_unit[unit].present) {
		cmn_err(CE_CONT, "acsi: booted from acsi%d, which does not answer\n", unit);
		return;
	}
	rootdev = makedevice(ACSI_MAJOR, (unit << 4) | slice);
	cmn_err(CE_CONT, "acsi: root on acsi%ds%x\n", unit, slice);
	/*
	 * swapconf, before init, adds swap from the path in swapfile,
	 * /dev/swap, which names the SCSI disk's slice: the same disk's
	 * swap slice by its /dev/dsk/acsiTsS name instead (the drivers
	 * pack makes them; rootdisk then points /dev/swap at it too).
	 */
	for (slice = 0; slice < V_NUMPAR; slice++)
		if (acsi_unit[unit].part[slice].p_tag == V_SWAP &&
		    acsi_unit[unit].part[slice].p_size > 0) {
			static char path[] = "/dev/dsk/acsi0s0";

			path[13] = '0' + unit;
			path[15] = "0123456789abcdef"[slice];
			strcpy(ACSI_SWAPPATH, path);
			cmn_err(CE_CONT, "acsi: swap on %s\n", path);
			return;
		}
	cmn_err(CE_CONT, "acsi: no swap slice on acsi%d\n", unit);
}

#else /* a loadable module */

#include <sys/conf.h>
#include "sys/moddefs.h"

extern int nulldev(), nodev();

static int acsi_load(), acsi_unload();
static struct cdevsw acsi_csw_was;
static struct bdevsw acsi_bsw_was;
static int (*acsi_size_was)();
static int acsi_row = -1;

MOD_MISC_WRAPPER(acsi, acsi_load, acsi_unload, "disks on the ACSI port (acsi)");

static int
acsi_load()
{
	int r = (int)(unsigned char)MAJOR[ACSI_MAJOR], s;

	/* the empty driver's rows, and nothing else's */
	if (r >= cdevcnt || r >= bdevcnt || shadowcsw[r].d_open != nulldev ||
	    shadowcsw[r].d_ioctl != nodev)
		return EEXIST;
	acsi_buf = (char *)dlm_stram_take(ACSI_BUF);
	if (acsi_buf == (char *)0)
		return ENOMEM;		/* no ST-RAM was set aside at boot */
	acsi_phys = (unsigned long)kvtophys(acsi_buf);
	if (acsi_probe() < 0) {
		dlm_stram_give((caddr_t)acsi_buf);
		return ENXIO;
	}
	acsi_csw_was = shadowcsw[r];
	acsi_bsw_was = shadowbsw[r];
	s = splhi();
	shadowcsw[r].d_open = acsiopen;
	shadowcsw[r].d_close = acsiclose;
	shadowcsw[r].d_read = acsiread;
	shadowcsw[r].d_write = acsiwrite;
	shadowcsw[r].d_ioctl = acsiioctl;
	shadowbsw[r].d_open = acsiopen;
	shadowbsw[r].d_close = acsiclose;
	shadowbsw[r].d_strategy = (void (*)())acsistrategy;
	shadowbsw[r].d_print = acsiprint;
	shadowbsw[r].d_size = acsisize;
	/* the size of a block device is asked of bdevsw itself (no gateway
	 * there): without it a read of /dev/dsk/ideUsS runs past the slice */
	acsi_size_was = bdevsw[r].d_size;
	bdevsw[r].d_size = acsisize;
	acsi_row = r;
	splx(s);
	return 0;
}

static int
acsi_unload()
{
	int unit, s;

	for (unit = 0; unit < ACSI_NUNIT; unit++)
		if (acsi_anyopen(&acsi_unit[unit]))
			return EBUSY;
	s = splhi();
	shadowcsw[acsi_row] = acsi_csw_was;
	shadowbsw[acsi_row] = acsi_bsw_was;
	bdevsw[acsi_row].d_size = acsi_size_was;
	splx(s);
	acsi_there = 0;
	dlm_stram_give((caddr_t)acsi_buf);
	return 0;
}

#endif /* ACSI_STATIC */
