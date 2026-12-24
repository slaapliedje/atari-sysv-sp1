/*
 * pcfs.c - a FAT12/16/32 filesystem for Atari System V, so the TOS side
 * of a disk can be mounted from Unix:
 *
 *	mount -F pcfs /dev/dsk/c1d0sf /tos		(read-only)
 *	mount -F pcfs -o rw /dev/dsk/c1d0sf /tos	(read and write)
 *	mount -F pcfs -o part=2 /dev/dsk/c1d0sf /tos2
 *
 * The device is a whole disk (slice f) or a single FAT volume. On a whole
 * disk the partition comes from the Atari (AHDI) root sector, its XGM
 * chain included, or else from a PC (MBR) partition table; part=N picks
 * the Nth FAT partition, counted from 1. A device whose first sector is
 * already a FAT boot sector (a floppy image, a partition device) is
 * mounted as it is.
 *
 * GEMDOS partitions (GEM, BGM) are FAT16 whatever their cluster count, as
 * TOS treats them, and their logical sectors may be larger than 512
 * bytes. Long (VFAT) names are read; 8.3 names are shown as stored: upper case, or
 * lower where the entry's case bits (byte 12: 0x08 name, 0x10 extension) say so.
 * Names are matched exactly; a name that differs from an existing one in
 * case only cannot be made ("File exists").
 *
 * Writing (-o rw): files and folders can be made, written, cut short,
 * renamed and removed. A name that is plain 8.3 in one case is stored as
 * TOS would store it; any other name gets a long name and a NAME~N.EXT
 * alias, which is what TOS shows. Every FAT copy is kept in step. Each
 * operation's blocks are handed to the disk driver before it returns.
 * One lock per mounted volume serialises everything.
 *
 * The buffer cache holds the volume in 512-byte blocks only: it finds a
 * buffer by its first block and does not see that two of different sizes
 * overlap. File data goes to and from the disk in runs of up to 8 KB all
 * the same (pc_run): through a buffer of the volume's own, from which a
 * read fills the 512-byte ones.
 *
 * Disk addresses are 512-byte blocks, so a volume may be up to 64 GB; a
 * directory entry is named by its "slot", block * 16 + entry in block.
 *
 * Files cannot be mapped (no getpage), so programs on it cannot be run
 * in place and mmap fails; read(2) and write(2) work.
 *
 * Built into the kernel like a stock filesystem: master.d-pcfs gives it a
 * vfssw row, pcinit() fills in the operations.
 */
#include <sys/types.h>
#include <sys/param.h>
#include <sys/sysmacros.h>
#include <sys/systm.h>
#include <sys/errno.h>
#include <sys/cred.h>
#include <sys/buf.h>
#include <sys/uio.h>
#include <sys/vfs.h>
#include <sys/vnode.h>
#include <sys/statvfs.h>
#include <sys/dirent.h>
#include <sys/pathname.h>
#include <sys/file.h>
#include <sys/fcntl.h>
#include <sys/open.h>
#include <sys/kmem.h>
#include <sys/conf.h>
#include <sys/mount.h>
#include <sys/cmn_err.h>
#include <sys/fstyp.h>
#include <sys/time.h>

#define	PCFS_VERSION	"pcfs 0.4"

/* mount data: mount -o part=N */
struct pcfs_args {
	int	part;		/* FAT partition on the disk, from 1; 0 = 1 */
	long	tzoff;		/* seconds west of GMT: FAT times are local */
	int	flags;		/* PCFS_FORCE */
};
#define	PCFS_FORCE	1	/* mount read-write though not cleanly unmounted */

struct pcnode;

struct pcmnt {
	struct vfs	*pm_vfs;
	struct vnode	*pm_devvp;
	dev_t		pm_dev;
	u_long		pm_pstart;	/* partition start, 512-byte blocks */
	u_long		pm_bps;		/* bytes per logical sector */
	u_long		pm_clsize;	/* bytes per cluster */
	u_long		pm_clblks;	/* 512-byte blocks per cluster */
	/* block numbers in the partition */
	u_long		pm_fatblk;	/* the first FAT in use */
	u_long		pm_fatblks;	/* blocks in one FAT */
	int		pm_nfats;	/* copies to keep in step */
	u_long		pm_rootblk;	/* FAT12/16 root directory */
	u_long		pm_rootents;
	u_long		pm_datablk;	/* cluster 2 */
	u_long		pm_fsinfo;	/* FAT32 FSInfo block, 0 none */
	u_long		pm_nclust;	/* data clusters (2 .. nclust+1) */
	u_long		pm_rootclus;	/* FAT32 root directory, else 0 */
	int		pm_fat;		/* 12, 16 or 32 */
	long		pm_free;	/* free clusters, -1 not counted yet */
	u_long		pm_rotor;	/* where the next free cluster is sought */
	long		pm_tzoff;	/* added to FAT (local) times */
	int		pm_part;
	int		pm_ro;
	int		pm_oflag;	/* how the device was opened */
	int		pm_changed;	/* written to since the mount */
	/* the "cleanly unmounted" bit of FAT entry 1 (FAT16 0x8000, FAT32
	 * 0x08000000): we clear it before the first change and set it
	 * again at unmount and at sync, when all our blocks are out */
	int		pm_nomark;	/* FAT12, or entry 1 is not a mark */
	int		pm_wasdirty;	/* found cleared at mount: not ours to set */
	int		pm_mark;	/* cleared by us, to be set again */
	int		pm_locked, pm_want;
	u_long		pm_goneseq;
	struct pcnode	*pm_nodes;	/* every node in use */
	struct pcnode	*pm_root;
	struct buf	*pm_run;	/* pc_run()'s, with PC_RUN blocks of room */
	/* what the last read ahead left in it: pm_ran blocks of the disk
	 * from pm_rablk; good until the next pc_run or change (pc_dirty) */
	daddr_t		pm_rablk;
	u_long		pm_ran;
};
#define	PC_RUN		16		/* blocks in one request */

/* a node: the root (key 0), a directory (key its first cluster), a file
 * (key the slot of its directory entry, | PN_FILEKEY), or a file removed
 * while open (PN_GONEKEY | a serial number: no entry any more, its
 * clusters are freed on the last close) */
#define	PN_FILEKEY	0x80000000
#define	PN_GONEKEY	0x70000000
#define	PN_GONE		1		/* pn_flag */

struct pcnode {
	struct vnode	pn_vnode;
	struct pcnode	*pn_next;
	struct pcmnt	*pn_pm;
	u_long		pn_key;
	u_long		pn_clus;	/* first cluster, 0 = none (or FAT12/16 root) */
	u_long		pn_size;	/* files */
	u_long		pn_ino;
	u_short		pn_attr;
	u_short		pn_date, pn_time;
	u_short		pn_flag;
	u_long		pn_lastidx;	/* cluster chain cache: cluster pn_lastcl */
	u_long		pn_lastcl;	/* is number pn_lastidx of the chain */
	u_long		pn_rdend;	/* where the last read ended */
};

#define	VTOPN(vp)	((struct pcnode *)(vp)->v_data)
#define	ROOTINO		2

#define	ATTR_RO		0x01
#define	ATTR_VOLUME	0x08
#define	ATTR_DIR	0x10
#define	ATTR_ARCH	0x20
#define	ATTR_LFN	0x0F

#define	EOC		0x0FFFFFFF	/* pc_fatent's end of chain */
#define	ISEOC(c)	((c) >= 0x0FFFFFF7)

int pcfstype;
extern struct vfsops pcvfsops;
extern struct vnodeops pcvnodeops;
extern int fs_nosys(), fs_rwlock(), fs_rwunlock(), fs_cmp(), fs_frlock(),
	fs_poll(), fs_pathconf();
extern struct vnode *makespecvp();
extern struct vfs *rootvfs;
extern int bdevcnt;

/* ---- the disk ---- */

static u_short
le16(p)
	u_char *p;
{
	return p[0] | (p[1] << 8);
}

static u_long
le32(p)
	u_char *p;
{
	return (u_long)p[0] | ((u_long)p[1] << 8) | ((u_long)p[2] << 16) |
	    ((u_long)p[3] << 24);
}

static u_long
be32(p)
	u_char *p;
{
	return ((u_long)p[0] << 24) | ((u_long)p[1] << 16) | ((u_long)p[2] << 8) |
	    (u_long)p[3];
}

static void
put16(p, v)
	u_char *p;
	u_long v;
{
	p[0] = v; p[1] = v >> 8;
}

static void
put32(p, v)
	u_char *p;
	u_long v;
{
	p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}

/* len bytes at byte off of 512-byte block blk of the device, read or
 * written through the buffer cache. A written block is left as a delayed
 * write: pc_flush() sends them on */
static int
pc_rawio(dev, blk, off, buf, len, wr)
	dev_t dev;
	u_long blk, off;
	caddr_t buf;
	u_long len;
	int wr;
{
	struct buf *bp;
	u_long o, n;
	int error;

	blk += off >> 9;
	o = off & 511;
	while (len > 0) {
		n = 512 - o;
		if (n > len)
			n = len;
		if (wr && n == 512)
			bp = getblk(dev, (daddr_t)blk, 512);
		else {
			bp = bread(dev, (daddr_t)blk, 512);
			if (bp->b_flags & B_ERROR) {
				error = geterror(bp);
				brelse(bp);
				return error ? error : EIO;
			}
		}
		if (wr) {
			bcopy(buf, bp->b_un.b_addr + o, n);
			bdwrite(bp);
		} else {
			bcopy(bp->b_un.b_addr + o, buf, n);
			brelse(bp);
		}
		blk++; o = 0; buf += n; len -= n;
	}
	return 0;
}

#define	pc_rawread(dev, base, off, dst, len) \
	pc_rawio(dev, (u_long)(base), (u_long)(off), (caddr_t)(dst), (u_long)(len), 0)
#define	pc_read(pm, blk, off, dst, len) \
	pc_rawio((pm)->pm_dev, (pm)->pm_pstart + (blk), (u_long)(off), (caddr_t)(dst), (u_long)(len), 0)
#define	pc_rawwrite(pm, blk, off, src, len) \
	pc_rawio((pm)->pm_dev, (pm)->pm_pstart + (blk), (u_long)(off), (caddr_t)(src), (u_long)(len), 1)
#define	pc_write(pm, blk, off, src, len) \
	(pc_dirty(pm), pc_rawwrite(pm, blk, off, src, len))

static void pc_dirty();

/* nblk blocks from blk of the device (absolute), read into or written
 * from the volume's own buffer. Its own, not the cache's: ngeteblk(8192)
 * throws out sixteen 512-byte buffers for each one it hands out, which
 * cost ten times what the larger requests saved. The volume is locked */
static int
pc_run(pm, blk, nblk, rw)
	struct pcmnt *pm;
	daddr_t blk;
	u_long nblk;
	int rw;
{
	struct buf *bp = pm->pm_run;
	dev_t dev = pm->pm_dev;
	int error = 0;

	pm->pm_ran = 0;
	bp->b_flags = B_BUSY | B_KERNBUF | rw;
	bp->b_edev = dev;
	bp->b_dev = (o_dev_t)cmpdev(dev);
	bp->b_blkno = blk;
	bp->b_bcount = nblk * 512;
	bp->b_resid = 0;
	bp->b_error = 0;
	(*bdevsw[getmajor(dev)].d_strategy)(bp);
	(void) biowait(bp);
	if (bp->b_flags & B_ERROR) {
		error = geterror(bp);
		if (!error)
			error = EIO;
	} else if (bp->b_resid)
		error = EIO;
	return error;
}

/* bring nblk blocks from blk into the cache with one request, as far as
 * none of them is there yet (one that is may be newer than the disk).
 * A failure is not reported: the bread of each block will tell */
static void
pc_fill(pm, blk, nblk)
	struct pcmnt *pm;
	daddr_t blk;
	u_long nblk;
{
	struct buf *b1;
	dev_t dev = pm->pm_dev;
	u_long i;

	for (i = 0; i < nblk && !incore(dev, blk + i, 512); i++)
		;
	nblk = i;
	if (nblk < 2)
		return;
	if (pc_run(pm, blk, nblk, B_READ) == 0)
		for (i = 0; i < nblk; i++) {
			b1 = getblk(dev, blk + i, 512);
			if (!(b1->b_flags & B_DONE)) {
				bcopy(pm->pm_run->b_un.b_addr + i * 512, b1->b_un.b_addr, 512);
				b1->b_resid = 0;
				b1->b_flags |= B_DONE;
			}
			brelse(b1);
		}
}

/* hand every block written so far to the disk driver */
static void
pc_flush(pm)
	struct pcmnt *pm;
{
	bflush(pm->pm_dev);
}

/* FAT entry 1 of the first FAT: *cleanp 1 when it says "cleanly
 * unmounted", 0 when it says not, -1 when it is no such mark (FAT12 has
 * none, and some TOS formatters leave other values there) */
static int
pc_getmark(pm, cleanp)
	struct pcmnt *pm;
	int *cleanp;
{
	u_char b[4];
	u_long v;
	int error;

	*cleanp = -1;
	if (pm->pm_fat == 12)
		return 0;
	if (error = pc_read(pm, pm->pm_fatblk, pm->pm_fat == 16 ? 2 : 4, b, 4))
		return error;
	if (pm->pm_fat == 16) {
		v = le16(b);
		if ((v & 0x7FFF) == 0x7FFF)
			*cleanp = (v & 0x8000) != 0;
	} else {
		v = le32(b);
		if ((v & 0x07FFFFFF) == 0x07FFFFFF)
			*cleanp = (v & 0x08000000) != 0;
	}
	return 0;
}

/* set or clear the mark in every FAT copy */
static void
pc_setmark(pm, clean)
	struct pcmnt *pm;
	int clean;
{
	u_char b[4];
	u_long blk, v;
	int k;

	for (k = 0; k < pm->pm_nfats; k++) {
		blk = pm->pm_fatblk + k * pm->pm_fatblks;
		if (pm->pm_fat == 16) {
			if (pc_read(pm, blk, 2, b, 2))
				continue;
			v = le16(b);
			put16(b, clean ? v | 0x8000 : v & ~0x8000);
			(void) pc_rawwrite(pm, blk, 2, b, 2);
		} else {
			if (pc_read(pm, blk, 4, b, 4))
				continue;
			v = le32(b);
			put32(b, clean ? v | 0x08000000 : v & ~0x08000000);
			(void) pc_rawwrite(pm, blk, 4, b, 4);
		}
	}
}

/* something on the volume is about to change: it is no longer as an
 * unmount left it, and says so before the change goes out */
static void
pc_dirty(pm)
	struct pcmnt *pm;
{
	pm->pm_ran = 0;
	if (pm->pm_mark || pm->pm_nomark || pm->pm_wasdirty)
		return;
	pm->pm_mark = 1;
	pc_setmark(pm, 0);
	bflush(pm->pm_dev);
}

/* every change is out: the volume is as an unmount would leave it */
static void
pc_clean(pm)
	struct pcmnt *pm;
{
	bflush(pm->pm_dev);
	if (!pm->pm_mark)
		return;
	bdwait();
	pc_setmark(pm, 1);
	pm->pm_mark = 0;
	bflush(pm->pm_dev);
}

/* one operation at a time on a volume */
static void
pc_lock(pm)
	struct pcmnt *pm;
{
	while (pm->pm_locked) {
		pm->pm_want = 1;
		sleep((caddr_t)pm, PINOD);
	}
	pm->pm_locked = 1;
}

static void
pc_unlock(pm)
	struct pcmnt *pm;
{
	pm->pm_locked = 0;
	if (pm->pm_want) {
		pm->pm_want = 0;
		wakeup((caddr_t)pm);
	}
}

/* ---- the FAT ---- */

/* where cluster c's entry is: byte offset in a FAT */
#define	FATPOS(pm, c)	((pm)->pm_fat == 12 ? (c) + (c) / 2 : \
			 (pm)->pm_fat == 16 ? (c) * 2 : (c) * 4)

/* the raw FAT entry for cluster c (0 = free) */
static int
pc_fatget(pm, c, vp)
	struct pcmnt *pm;
	u_long c, *vp;
{
	u_char b[4];
	u_long v;
	int error;

	if (error = pc_read(pm, pm->pm_fatblk, FATPOS(pm, c), b,
	    pm->pm_fat == 32 ? 4 : 2))
		return error;
	switch (pm->pm_fat) {
	case 12:
		v = le16(b);
		v = (c & 1) ? v >> 4 : v & 0xFFF;
		break;
	case 16:
		v = le16(b);
		break;
	default:
		v = le32(b) & 0x0FFFFFFF;
	}
	*vp = v;
	return 0;
}

/* set cluster c's entry, in every FAT copy; v is a cluster, 0 or EOC */
static int
pc_fatput(pm, c, v)
	struct pcmnt *pm;
	u_long c, v;
{
	u_char b[4];
	u_long blk, pos = FATPOS(pm, c), w;
	int k, error;

	if (c < 2 || c >= pm->pm_nclust + 2)
		return EIO;
	if (!pm->pm_changed) {
		pm->pm_changed = 1;
		if (pm->pm_fsinfo) {
			/* the free count kept there is no longer true: say
			 * "not known" until unmount writes the real one */
			put32(b, 0xFFFFFFFF);
			(void) pc_write(pm, pm->pm_fsinfo, 488, b, 4);
			(void) pc_write(pm, pm->pm_fsinfo, 492, b, 4);
		}
	}
	for (k = 0; k < pm->pm_nfats; k++) {
		blk = pm->pm_fatblk + k * pm->pm_fatblks;
		switch (pm->pm_fat) {
		case 12:
			if (error = pc_read(pm, blk, pos, b, 2))
				return error;
			w = le16(b);
			if (c & 1)
				w = (w & 0x000F) | ((v & 0xFFF) << 4);
			else
				w = (w & 0xF000) | (v & 0xFFF);
			put16(b, w);
			error = pc_write(pm, blk, pos, b, 2);
			break;
		case 16:
			put16(b, v & 0xFFFF);
			error = pc_write(pm, blk, pos, b, 2);
			break;
		default:
			if (error = pc_read(pm, blk, pos, b, 4))
				return error;
			put32(b, (le32(b) & 0xF0000000) | (v & 0x0FFFFFFF));
			error = pc_write(pm, blk, pos, b, 4);
		}
		if (error)
			return error;
	}
	return 0;
}

/* the cluster after c in its chain, or EOC at the end of a chain (also
 * for a bad or free entry, which ends it too) */
static int
pc_fatent(pm, c, next)
	struct pcmnt *pm;
	u_long c, *next;
{
	u_long v;
	int error;

	if (c < 2 || c >= pm->pm_nclust + 2) {
		*next = EOC;
		return 0;
	}
	if (error = pc_fatget(pm, c, &v))
		return error;
	if (pm->pm_fat == 12 && v >= 0xFF7 || pm->pm_fat == 16 && v >= 0xFFF7 ||
	    v >= 0x0FFFFFF7 || v < 2 || v >= pm->pm_nclust + 2)
		v = EOC;
	*next = v;
	return 0;
}

/* a free cluster, marked as the end of a chain and, when prev is a
 * cluster, linked after it */
static int
pc_alloc(pm, prev, cp)
	struct pcmnt *pm;
	u_long prev, *cp;
{
	u_long c = pm->pm_rotor, i, v;
	int error;

	for (i = 0; i < pm->pm_nclust; i++, c++) {
		if (c < 2 || c >= pm->pm_nclust + 2)
			c = 2;
		if ((i & 2047) == 2047)
			delay(1);	/* a full volume: not all at once */
		if (error = pc_fatget(pm, c, &v))
			return error;
		if (v == 0)
			break;
	}
	if (i >= pm->pm_nclust)
		return ENOSPC;
	if (error = pc_fatput(pm, c, EOC))
		return error;
	if (prev && (error = pc_fatput(pm, prev, c))) {
		(void) pc_fatput(pm, c, 0);
		return error;
	}
	pm->pm_rotor = c + 1;
	if (pm->pm_free > 0)
		pm->pm_free--;
	*cp = c;
	return 0;
}

/* free the chain that starts at c */
static int
pc_freechain(pm, c)
	struct pcmnt *pm;
	u_long c;
{
	u_long next, n;
	int error;

	for (n = 0; c >= 2 && c < pm->pm_nclust + 2 && n <= pm->pm_nclust; n++) {
		if (error = pc_fatent(pm, c, &next))
			return error;
		if (error = pc_fatput(pm, c, 0))
			return error;
		if (pm->pm_free >= 0)
			pm->pm_free++;
		if (c < pm->pm_rotor)
			pm->pm_rotor = c;
		c = next;
	}
	return 0;
}

#define	CLBLK(pm, c)	((pm)->pm_datablk + ((c) - 2) * (pm)->pm_clblks)

/* fill cluster c with zeros */
static void
pc_zerocl(pm, c)
	struct pcmnt *pm;
	u_long c;
{
	struct buf *bp;
	u_long i;

	for (i = 0; i < pm->pm_clblks; i++) {
		bp = getblk(pm->pm_dev, (daddr_t)(pm->pm_pstart + CLBLK(pm, c) + i), 512);
		clrbuf(bp);
		bdwrite(bp);
	}
}

/* cluster number idx of pn's chain, or 0 past its end */
static int
pc_clusterof(pn, idx, clp)
	struct pcnode *pn;
	u_long idx, *clp;
{
	struct pcmnt *pm = pn->pn_pm;
	u_long c, i, n;
	int error;

	if (pn->pn_lastcl && pn->pn_lastidx <= idx) {
		c = pn->pn_lastcl; i = pn->pn_lastidx;
	} else {
		c = pn->pn_clus; i = 0;
	}
	for (n = 0; i < idx; i++) {
		if (c < 2 || ISEOC(c) || ++n > pm->pm_nclust) {
			*clp = 0;
			return 0;
		}
		if (error = pc_fatent(pm, c, &c))
			return error;
	}
	if (c < 2 || ISEOC(c)) {
		*clp = 0;
		return 0;
	}
	pn->pn_lastidx = idx; pn->pn_lastcl = c;
	*clp = c;
	return 0;
}

/* cluster number idx of pn's chain, the chain made longer to hold it */
static int
pc_extendto(pn, idx, clp)
	struct pcnode *pn;
	u_long idx, *clp;
{
	struct pcmnt *pm = pn->pn_pm;
	u_long c, i, n, next;
	int error;

	if (error = pc_clusterof(pn, idx, &c))
		return error;
	if (c) {
		*clp = c;
		return 0;
	}
	if (pn->pn_clus < 2) {
		if (error = pc_alloc(pm, (u_long)0, &c))
			return error;
		pn->pn_clus = c;
		i = 0;
	} else {
		if (pn->pn_lastcl && pn->pn_lastidx < idx) {
			c = pn->pn_lastcl; i = pn->pn_lastidx;
		} else {
			c = pn->pn_clus; i = 0;
		}
		for (n = 0;; n++) {		/* to the last cluster */
			if (error = pc_fatent(pm, c, &next))
				return error;
			if (ISEOC(next))
				break;
			if (n > pm->pm_nclust)
				return EIO;
			c = next; i++;
		}
	}
	while (i < idx) {
		if (error = pc_alloc(pm, c, &next))
			return error;
		c = next; i++;
	}
	pn->pn_lastidx = i; pn->pn_lastcl = c;
	*clp = c;
	return 0;
}

/* ---- partitions ---- */

static int
isfatboot(b)
	u_char *b;
{
	u_long bps = le16(b + 11), spc = b[13];

	if (bps < 512 || bps > 32768 || (bps & (bps - 1)))
		return 0;
	if (spc == 0 || (spc & (spc - 1)))
		return 0;
	if (le16(b + 14) == 0 || b[16] == 0 || b[16] > 2)
		return 0;
	return 1;
}

static int
ahdi_gem(id)
	u_char *id;
{
	return id[0] == 'G' && id[1] == 'E' && id[2] == 'M' ||
	    id[0] == 'B' && id[1] == 'G' && id[2] == 'M' ||
	    id[0] == 'F' && id[1] == '3' && id[2] == '2';
}

/* the start of FAT partition n (1..) on a whole disk; *gem set for a
 * GEMDOS (AHDI GEM/BGM) one */
static int
pc_findpart(dev, n, startp, gemp)
	dev_t dev;
	int n;
	u_long *startp;
	int *gemp;
{
	u_char *b;
	u_char *e;
	u_long xstart, xs, nx;
	int i, found = 0, error, guard;

	b = (u_char *)kmem_alloc(512, KM_SLEEP);
	if (error = pc_rawread(dev, 0, 0, b, 512))
		goto out;
	if (isfatboot(b) && !(b[0x1C6] & 1 && ahdi_gem(b + 0x1C7))) {
		/* a bare volume; "partition 1" is all of it */
		if (n == 1) {
			*startp = 0; *gemp = 0;
			found = 1;
		}
		goto out;
	}
	/* AHDI: four 12-byte entries at 0x1C6: flag, id[3], start, size */
	for (i = 0; i < 4 && !found; i++) {
		e = b + 0x1C6 + i * 12;
		if (!(e[0] & 1))
			continue;
		if (ahdi_gem(e + 1)) {
			if (--n == 0) {
				*startp = be32(e + 4); *gemp = (e[1] != 'F');
				found = 1;
			}
		} else if (e[1] == 'X' && e[2] == 'G' && e[3] == 'M') {
			/* the extended chain: each sector's first entry is a
			 * partition (from that sector), its second the next
			 * link (from the first XGM's start) */
			u_char *x = (u_char *)kmem_alloc(512, KM_SLEEP);

			xstart = be32(e + 4);
			xs = xstart;
			for (guard = 0; guard < 64 && !found; guard++) {
				if (error = pc_rawread(dev, xs, 0, x, 512))
					break;
				if ((x[0x1C6] & 1) && ahdi_gem(x + 0x1C7) && --n == 0) {
					*startp = xs + be32(x + 0x1C6 + 4);
					*gemp = (x[0x1C7] != 'F');
					found = 1;
				}
				if (!(x[0x1C6 + 12] & 1) || x[0x1C7 + 12] != 'X')
					break;
				nx = xstart + be32(x + 0x1C6 + 12 + 4);
				if (nx == xs)
					break;
				xs = nx;
			}
			kmem_free(x, 512);
			if (error)
				goto out;
		}
	}
	if (!found && b[510] == 0x55 && b[511] == 0xAA) {
		/* MBR: 16-byte entries at 0x1BE, type at +4, start (LE) at +8 */
		for (i = 0; i < 4 && !found; i++) {
			e = b + 0x1BE + i * 16;
			switch (e[4]) {
			case 0x01: case 0x04: case 0x06: case 0x0B: case 0x0C:
			case 0x0E:
				if (--n == 0) {
					*startp = le32(e + 8); *gemp = 0;
					found = 1;
				}
			}
		}
	}
out:
	kmem_free(b, 512);
	if (error)
		return error;
	return found ? 0 : ENXIO;
}

/* the boot sector at pm_pstart */
static int
pc_readbpb(pm, gem)
	struct pcmnt *pm;
	int gem;
{
	u_char *b;
	u_long bps, spc, res, nfats, rootents, total, fatsz, rootsecs, datasecs,
	    sh, maxent, fl, fsi;
	int error;

	b = (u_char *)kmem_alloc(512, KM_SLEEP);
	if (error = pc_read(pm, 0, 0, b, 512))
		goto out;
	if (!isfatboot(b)) {
		error = EINVAL;
		goto out;
	}
	bps = le16(b + 11); spc = b[13]; res = le16(b + 14); nfats = b[16];
	rootents = le16(b + 17);
	total = le16(b + 19);
	if (total == 0)
		total = le32(b + 32);
	fatsz = le16(b + 22);
	if (fatsz == 0)
		fatsz = le32(b + 36);
	if (total == 0 || fatsz == 0) {
		error = EINVAL;
		goto out;
	}
	rootsecs = (rootents * 32 + bps - 1) / bps;
	if (res + nfats * fatsz + rootsecs >= total) {
		error = EINVAL;
		goto out;
	}
	sh = bps / 512;
	if (total > 0x07FFFFFF / sh) {		/* slots are 32 bits: 64 GB */
		error = EFBIG;
		goto out;
	}
	datasecs = total - res - nfats * fatsz - rootsecs;
	pm->pm_bps = bps;
	pm->pm_clsize = bps * spc;
	pm->pm_clblks = spc * sh;
	pm->pm_fatblk = res * sh;
	pm->pm_fatblks = fatsz * sh;
	pm->pm_nfats = nfats;
	pm->pm_rootblk = (res + nfats * fatsz) * sh;
	pm->pm_rootents = rootents;
	pm->pm_datablk = pm->pm_rootblk + rootsecs * sh;
	pm->pm_nclust = datasecs / spc;
	pm->pm_fsinfo = 0;
	if (rootents == 0 && le16(b + 22) == 0) {
		pm->pm_fat = 32;
		pm->pm_rootclus = le32(b + 44);
		fl = le16(b + 40);
		if ((fl & 0x80) && (fl & 0x0F) < nfats) {
			/* not mirrored: one FAT is the live one */
			pm->pm_fatblk += (fl & 0x0F) * pm->pm_fatblks;
			pm->pm_nfats = 1;
		}
		fsi = le16(b + 48);
		if (fsi != 0 && fsi != 0xFFFF && fsi < res &&
		    pc_read(pm, fsi * sh, 0, b, 512) == 0 &&
		    le32(b) == 0x41615252 && le32(b + 484) == 0x61417272)
			pm->pm_fsinfo = fsi * sh;
	} else if (gem || pm->pm_nclust >= 4085)
		pm->pm_fat = 16;
	else
		pm->pm_fat = 12;
	/* the FAT must hold every cluster */
	maxent = pm->pm_fat == 32 ? fatsz * (bps / 4) :
	    pm->pm_fat == 16 ? fatsz * (bps / 2) : fatsz * bps * 2 / 3;
	if (pm->pm_nclust + 2 > maxent)
		pm->pm_nclust = maxent - 2;
	pm->pm_free = -1;
	pm->pm_rotor = 2;
	if (pm->pm_fsinfo) {
		/* b is still the FSInfo block: its count saves reading the
		 * whole FAT (megabytes on a USB stick) for a df, and the
		 * place to look for a free cluster the same for a write.
		 * pc_mount() forgets the count of a volume left in use */
		fl = le32(b + 488);
		if (fl <= pm->pm_nclust)
			pm->pm_free = fl;
		fl = le32(b + 492);
		if (fl >= 2 && fl < pm->pm_nclust + 2)
			pm->pm_rotor = fl;
	}
out:
	kmem_free(b, 512);
	return error;
}

/* ---- times ---- */

static short mdays[] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };

static long
pc_unixtime(date, time)
	u_short date, time;
{
	int y = ((date >> 9) & 0x7F) + 1980, m = (date >> 5) & 0xF,
	    d = date & 0x1F;
	long days;

	if (date == 0 || m < 1 || m > 12 || d < 1)
		return 0;
	days = (y - 1970) * 365L + (y - 1969) / 4 + mdays[m - 1] + d - 1;
	if (m > 2 && (y & 3) == 0)
		days++;
	return days * 86400L + ((time >> 11) & 0x1F) * 3600L +
	    ((time >> 5) & 0x3F) * 60L + (time & 0x1F) * 2L;
}

/* Unix (GMT) seconds as a FAT date and time, which are local */
static void
pc_dostime(pm, t, datep, timep)
	struct pcmnt *pm;
	long t;
	u_short *datep, *timep;
{
	long days, rem;
	int y, m, leap;

	t -= pm->pm_tzoff;
	if (t < 315532800L) {			/* before 1980 */
		*datep = (1 << 5) | 1; *timep = 0;
		return;
	}
	days = t / 86400L; rem = t % 86400L;
	for (y = 1970;; y++) {
		leap = (y & 3) == 0;
		if (days < 365 + leap)
			break;
		days -= 365 + leap;
	}
	for (m = 11; m > 0; m--)
		if (days >= mdays[m] + (leap && m >= 2))
			break;
	days -= mdays[m] + (leap && m >= 2);
	if (y > 2107)
		y = 2107;
	*datep = ((y - 1980) << 9) | ((m + 1) << 5) | (days + 1);
	*timep = ((rem / 3600) << 11) | ((rem % 3600 / 60) << 5) | (rem % 60 / 2);
}

/* ---- nodes ---- */

/* the node with this key if one is in use, not held */
static struct pcnode *
pc_active(pm, key)
	struct pcmnt *pm;
	u_long key;
{
	struct pcnode *pn;

	for (pn = pm->pm_nodes; pn; pn = pn->pn_next)
		if (pn->pn_key == key)
			return pn;
	return 0;
}

/* the node with this key, held; made from the entry fields when new */
static struct pcnode *
pc_getnode(pm, key, clus, size, attr, date, time, ino)
	struct pcmnt *pm;
	u_long key, clus, size;
	u_short attr, date, time;
	u_long ino;
{
	struct pcnode *pn;
	struct vnode *vp;

	if (pn = pc_active(pm, key)) {
		VN_HOLD(&pn->pn_vnode);
		return pn;
	}
	pn = (struct pcnode *)kmem_zalloc(sizeof *pn, KM_SLEEP);
	pn->pn_pm = pm;
	pn->pn_key = key;
	pn->pn_clus = clus;
	pn->pn_size = (attr & ATTR_DIR) ? 0 : size;
	pn->pn_attr = attr;
	pn->pn_date = date; pn->pn_time = time;
	pn->pn_ino = ino;
	vp = &pn->pn_vnode;
	VN_INIT(vp, pm->pm_vfs, (attr & ATTR_DIR) ? VDIR : VREG, 0);
	vp->v_op = &pcvnodeops;
	vp->v_data = (caddr_t)pn;
	pn->pn_next = pm->pm_nodes;
	pm->pm_nodes = pn;
	return pn;
}

static void
pc_freenode(pn)
	struct pcnode *pn;
{
	struct pcnode **pp;

	for (pp = &pn->pn_pm->pm_nodes; *pp; pp = &(*pp)->pn_next)
		if (*pp == pn) {
			*pp = pn->pn_next;
			break;
		}
	kmem_free(pn, sizeof *pn);
}

#define	DIRINO(c)	((c) == 0 ? ROOTINO : 0x40000000 | (c))
#define	FILEINO(slot)	(0x10 + (slot))

/* ---- directories ---- */

#define	pc_readslot(pm, slot, e)	pc_read(pm, (slot) >> 4, ((slot) & 15) * 32, e, 32)
#define	pc_writeslot(pm, slot, e)	pc_write(pm, (slot) >> 4, ((slot) & 15) * 32, e, 32)

/* entry i of directory pn: its slot, and the entry itself when ent is
 * given; ENOENT past the end of the directory's space */
static int
pc_dirent(pn, i, ent, slotp)
	struct pcnode *pn;
	u_long i;
	u_char *ent;
	u_long *slotp;
{
	struct pcmnt *pm = pn->pn_pm;
	u_long per = pm->pm_clsize / 32, c, slot;
	int error;

	if (pn->pn_clus == 0) {		/* the FAT12/16 root */
		if (i >= pm->pm_rootents)
			return ENOENT;
		slot = pm->pm_rootblk * 16 + i;
	} else {
		if (error = pc_clusterof(pn, i / per, &c))
			return error;
		if (c == 0)
			return ENOENT;
		slot = CLBLK(pm, c) * 16 + i % per;
	}
	*slotp = slot;
	return ent ? pc_readslot(pm, slot, ent) : 0;
}

static u_char
lfnsum(e)
	u_char *e;
{
	u_char s = 0;
	int i;

	for (i = 0; i < 11; i++)
		s = ((s & 1) ? 0x80 : 0) + (s >> 1) + e[i];
	return s;
}

/* 8.3 name as stored: upper case, but lower where the case bits of
 * byte 12 are set (0x08 the name, 0x10 the extension), which is how
 * Windows, Linux and we keep "readme.txt" without a long name. TOS
 * ignores the bits and shows upper case. */
static int
shortname(e, nm)
	u_char *e;
	char *nm;
{
	int i, n = 0;
	u_char c;

	for (i = 0; i < 8 && e[i] != ' '; i++) {
		c = (i == 0 && e[0] == 0x05) ? 0xE5 : e[i];
		nm[n++] = ((e[12] & 0x08) && c >= 'A' && c <= 'Z') ? c + 32 : c;
	}
	if (e[8] != ' ') {
		nm[n++] = '.';
		for (i = 8; i < 11 && e[i] != ' '; i++)
			nm[n++] = ((e[12] & 0x10) && e[i] >= 'A' && e[i] <= 'Z') ?
			    e[i] + 32 : e[i];
	}
	nm[n] = 0;
	return n;
}

/*
 * The next real entry of directory pn at or after index *ip: its name
 * (the long one when present and its checksum matches), the 32-byte 8.3
 * entry, its slot and index, and the index of the first entry that
 * belongs to it (its long-name entries come first). *ip is left past it.
 * ENOENT at the end.
 */
struct pcscan {
	char	name[MAXNAMELEN];
	u_char	ent[32];
	u_long	slot;
	u_long	idx, first;
};

static char lfnpos[] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };

static int
pc_nextent(pn, ip, s)
	struct pcnode *pn;
	u_long *ip;
	struct pcscan *s;
{
	u_char *e = s->ent;
	char lfn[MAXNAMELEN];
	int lfnok = 0, seq, j, k, pos;
	u_char sum = 0;
	u_short ch;
	u_long lfnstart = 0;
	int error;

	for (;;) {
		if (error = pc_dirent(pn, *ip, e, &s->slot))
			return error;
		s->idx = (*ip)++;
		if (e[0] == 0)
			return ENOENT;
		if (e[0] == 0xE5) {
			lfnok = 0;
			continue;
		}
		if ((e[11] & 0x3F) == ATTR_LFN) {
			seq = e[0] & 0x1F;
			if (e[0] & 0x40) {
				bzero(lfn, sizeof lfn);
				sum = e[13];
				lfnok = seq;
				lfnstart = s->idx;
			} else if (!lfnok || seq != lfnok - 1 || e[13] != sum) {
				lfnok = 0;
				continue;
			} else
				lfnok = seq;
			if (seq < 1 || seq > 20) {
				lfnok = 0;
				continue;
			}
			pos = (seq - 1) * 13;
			for (j = 0; j < 13; j++) {
				ch = le16(e + lfnpos[j]);
				if (ch == 0 || ch == 0xFFFF)
					break;
				if (pos + j < MAXNAMELEN - 1)
					lfn[pos + j] = ch < 256 ? ch : '?';
			}
			continue;
		}
		if (e[11] & ATTR_VOLUME) {
			lfnok = 0;
			continue;
		}
		if (lfnok == 1 && lfnsum(e) == sum && lfn[0]) {
			for (k = 0; lfn[k] && k < MAXNAMELEN - 1; k++)
				s->name[k] = lfn[k];
			s->name[k] = 0;
			s->first = lfnstart;
		} else {
			shortname(e, s->name);
			s->first = s->idx;
		}
		return 0;
	}
}

static u_long
entclus(pm, e)
	struct pcmnt *pm;
	u_char *e;
{
	u_long c = le16(e + 26);

	if (pm->pm_fat == 32)
		c |= (u_long)le16(e + 20) << 16;
	return c;
}

static void
setentclus(pm, e, c)
	struct pcmnt *pm;
	u_char *e;
	u_long c;
{
	put16(e + 26, c & 0xFFFF);
	if (pm->pm_fat == 32)
		put16(e + 20, c >> 16);
}

/* the directory node for first cluster c (0 or the FAT32 root: the root) */
static int
pc_dirnode(pm, c, pnp)
	struct pcmnt *pm;
	u_long c;
	struct pcnode **pnp;
{
	struct pcnode *pn;
	u_char e[32];
	u_long slot;

	if (c == 0 || c == pm->pm_rootclus) {
		VN_HOLD(&pm->pm_root->pn_vnode);
		*pnp = pm->pm_root;
		return 0;
	}
	pn = pc_getnode(pm, c, c, (u_long)0, ATTR_DIR, 0, 0, DIRINO(c));
	if (pn->pn_date == 0 && pc_dirent(pn, (u_long)0, e, &slot) == 0 && e[0] == '.') {
		pn->pn_date = le16(e + 24);
		pn->pn_time = le16(e + 22);
	}
	*pnp = pn;
	return 0;
}

static int
nameeq(a, b)
	char *a, *b;
{
	u_char x, y;

	for (;; a++, b++) {
		x = *a; y = *b;
		if (x >= 'A' && x <= 'Z') x += 32;
		if (y >= 'A' && y <= 'Z') y += 32;
		if (x != y)
			return 0;
		if (x == 0)
			return 1;
	}
}

/* the entry called nm in directory dp, by its long name or its 8.3 one.
 * Names are matched exactly, case and all, as on any Unix filesystem. */
static int
pc_find(dp, nm, s)
	struct pcnode *dp;
	char *nm;
	struct pcscan *s;
{
	char sn[13];
	u_long i = 0;
	int error;

	while ((error = pc_nextent(dp, &i, s)) == 0) {
		if (s->ent[0] == '.')
			continue;
		if (strcmp(s->name, nm) == 0)
			return 0;
		if (s->first != s->idx) {
			shortname(s->ent, sn);
			if (strcmp(sn, nm) == 0)
				return 0;
		}
	}
	return error;
}

/* EEXIST when directory dp has a name that differs from nm in case only
 * (entries ig[0]..ig[1] and ig[2]..ig[3] aside): FAT, TOS and every other
 * system that reads the volume take such names for the same file, so a
 * folder cannot hold both */
static int
pc_caseclash(dp, nm, ig)
	struct pcnode *dp;
	char *nm;
	u_long *ig;
{
	struct pcscan *s;
	char sn[13];
	u_long i = 0;
	int error;

	s = (struct pcscan *)kmem_alloc(sizeof *s, KM_SLEEP);
	while ((error = pc_nextent(dp, &i, s)) == 0) {
		if (s->ent[0] == '.')
			continue;
		if (ig && (s->idx >= ig[0] && s->idx <= ig[1] ||
		    s->idx >= ig[2] && s->idx <= ig[3]))
			continue;
		if (nameeq(s->name, nm)) {
			error = EEXIST;
			break;
		}
		if (s->first != s->idx) {
			shortname(s->ent, sn);
			if (nameeq(sn, nm)) {
				error = EEXIST;
				break;
			}
		}
	}
	kmem_free((caddr_t)s, sizeof *s);
	return error == ENOENT ? 0 : error;
}

/* the node for a found entry, held */
static int
pc_entnode(pm, s, pnp)
	struct pcmnt *pm;
	struct pcscan *s;
	struct pcnode **pnp;
{
	u_long c = entclus(pm, s->ent);

	if (s->ent[11] & ATTR_DIR) {
		if (c < 2)
			return ENOENT;
		*pnp = pc_getnode(pm, c, c, (u_long)0, s->ent[11], le16(s->ent + 24),
		    le16(s->ent + 22), DIRINO(c));
	} else
		*pnp = pc_getnode(pm, s->slot | PN_FILEKEY, c, le32(s->ent + 28),
		    s->ent[11], le16(s->ent + 24), le16(s->ent + 22),
		    FILEINO(s->slot));
	return 0;
}

/* ---- changing directories ---- */

static char shortok[] = "$%'-_@~`!(){}^#&";

static int
inset(set, c)
	char *set;
	int c;
{
	for (; *set; set++)
		if (*set == c)
			return 1;
	return 0;
}

/*
 * The 8.3 form of a new name. Returns 0 when the name is plain 8.3 in one
 * case: sn is then the whole entry name. Returns 1 when it needs a long
 * name: sn holds the base its alias is made from (*blenp characters, the
 * extension in place). Returns -1 for a name FAT cannot hold.
 */
static int
pc_mkshort(nm, len, sn, blenp, ntp)
	char *nm;
	int len;
	u_char *sn;
	int *blenp, *ntp;
{
	int i, dot = -1, bl, el, fit = 1, s0, n;
	int blow = 0, bup = 0, elow = 0, eup = 0;
	u_char c;

	if (len < 1 || nm[len - 1] == ' ' || nm[len - 1] == '.')
		return -1;
	for (i = 0; i < len; i++) {
		c = nm[i];
		if (c < 0x20 || c == 0x7F || inset("\"*/:<>?\\|", c))
			return -1;
		if (c == '.')
			dot = i;
	}
	for (i = 0; i < 11; i++)
		sn[i] = ' ';
	bl = dot < 0 ? len : dot;
	el = dot < 0 ? 0 : len - dot - 1;
	if (bl < 1 || bl > 8 || el > 3)
		fit = 0;
	for (i = 0; i < len && fit; i++) {
		c = nm[i];
		if (i == dot)
			continue;
		if (c >= 'a' && c <= 'z') {
			if (dot >= 0 && i > dot)
				elow = 1;
			else
				blow = 1;
		} else if (c >= 'A' && c <= 'Z') {
			if (dot >= 0 && i > dot)
				eup = 1;
			else
				bup = 1;
		} else if (!(c >= '0' && c <= '9') && !inset(shortok, c))
			fit = 0;
	}
	*ntp = 0;
	/* one case in the name and one in the extension: an 8.3 entry and
	 * its case bits hold it exactly */
	if (fit && !(blow && bup) && !(elow && eup)) {
		*ntp = (blow ? 0x08 : 0) | (elow ? 0x10 : 0);
		for (i = 0; i < bl; i++)
			sn[i] = (nm[i] >= 'a' && nm[i] <= 'z') ? nm[i] - 32 : nm[i];
		for (i = 0; i < el; i++) {
			c = nm[dot + 1 + i];
			sn[8 + i] = (c >= 'a' && c <= 'z') ? c - 32 : c;
		}
		return 0;
	}
	for (s0 = 0; s0 < len && (nm[s0] == '.' || nm[s0] == ' '); s0++)
		;
	if (dot <= s0)
		dot = -1;			/* ".profile": no extension */
	for (n = 0, i = s0; i < (dot < 0 ? len : dot) && n < 8; i++) {
		c = nm[i];
		if (c == ' ' || c == '.')
			continue;
		if (c >= 'a' && c <= 'z')
			c -= 32;
		else if (!(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9') &&
		    !inset(shortok, c))
			c = '_';
		sn[n++] = c;
	}
	if (n == 0)
		sn[n++] = '_';
	*blenp = n;
	if (dot >= 0)
		for (n = 0, i = dot + 1; i < len && n < 3; i++) {
			c = nm[i];
			if (c == ' ')
				continue;
			if (c >= 'a' && c <= 'z')
				c -= 32;
			else if (!(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9') &&
			    !inset(shortok, c))
				c = '_';
			sn[8 + n++] = c;
		}
	return 1;
}

#define	NTAIL	8192		/* aliases NAME~1 .. NAME~8191 */

/* alias number n of base sn (blen characters) into out */
static void
pc_alias(sn, blen, n, out)
	u_char *sn, *out;
	int blen;
	u_long n;
{
	char dig[8];
	int d = 0, keep, i;

	do {
		dig[d++] = '0' + n % 10;
		n /= 10;
	} while (n);
	keep = blen < 7 - d ? blen : 7 - d;
	for (i = 0; i < 11; i++)
		out[i] = i < keep || i >= 8 ? sn[i] : ' ';
	out[keep] = '~';
	for (i = 0; i < d; i++)
		out[keep + 1 + i] = dig[d - 1 - i];
}

/* if entry e is an alias of base sn, note its number in the bitmap */
static void
pc_tailmark(e, sn, blen, map)
	u_char *e, *sn, *map;
	int blen;
{
	int l, p, i, d, keep;
	u_long n = 0;

	if (e[8] != sn[8] || e[9] != sn[9] || e[10] != sn[10])
		return;
	for (l = 8; l > 0 && e[l - 1] == ' '; l--)
		;
	for (p = l - 1; p >= 0 && e[p] != '~'; p--)
		;
	if (p < 0 || p == l - 1)
		return;
	d = l - 1 - p;
	for (i = p + 1; i < l; i++) {
		if (e[i] < '0' || e[i] > '9')
			return;
		n = n * 10 + (e[i] - '0');
	}
	keep = blen < 7 - d ? blen : 7 - d;
	if (p != keep || n == 0 || n >= NTAIL)
		return;
	for (i = 0; i < keep; i++)
		if (e[i] != sn[i])
			return;
	map[n >> 3] |= 1 << (n & 7);
}

/* mark entries first..last of directory dp as deleted */
static int
pc_delents(dp, first, last)
	struct pcnode *dp;
	u_long first, last;
{
	struct pcmnt *pm = dp->pn_pm;
	u_char e[32];
	u_long i, slot;
	int error;

	for (i = first; i <= last; i++) {
		if (error = pc_dirent(dp, i, e, &slot))
			return error;
		e[0] = 0xE5;
		if (error = pc_writeslot(pm, slot, e))
			return error;
	}
	return 0;
}

/*
 * A new entry called nm in directory dp. proto is its 32-byte entry: the
 * name is filled in here. The entries with index ig[0]..ig[1] and
 * ig[2]..ig[3] do not count when the 8.3 name is checked for a clash
 * (a rename's old entries, which go afterwards). The slot of the new
 * entry is returned. The caller has checked that no entry is called nm.
 */
static int
pc_newent(dp, nm, proto, ig, slotp)
	struct pcnode *dp;
	char *nm;
	u_char *proto;
	u_long *ig, *slotp;
{
	struct pcmnt *pm = dp->pn_pm;
	u_long per = pm->pm_clsize / 32;
	u_char e[32], sn[11], *map = 0;
	u_long i, slot, run = 0, runstart = 0, fidx = 0, c, n;
	long endmark = -1;
	int len = strlen(nm), kind, blen = 0, need, found = 0, isfree, k, j,
	    seq, pos, nt = 0, error = 0;
	u_char sum;

	if (len > 255)
		return ENAMETOOLONG;
	if ((kind = pc_mkshort(nm, len, sn, &blen, &nt)) < 0)
		return EINVAL;
	need = kind ? 1 + (len + 12) / 13 : 1;
	if (error = pc_caseclash(dp, nm, ig))
		return error;
	if (kind)
		map = (u_char *)kmem_zalloc(NTAIL / 8, KM_SLEEP);
	for (i = 0;; i++) {
		if (error = pc_dirent(dp, i, e, &slot)) {
			if (error != ENOENT)
				goto out;
			error = 0;
			break;
		}
		if (endmark < 0 && e[0] == 0)
			endmark = i;
		isfree = endmark >= 0 || e[0] == 0xE5;
		if (isfree) {
			if (found) {
				if (endmark >= 0)
					break;		/* nothing in use after it */
				continue;
			}
			if (run++ == 0)
				runstart = i;
			if (run >= need) {
				found = 1;
				fidx = runstart;
				if (endmark >= 0)
					break;
			}
			continue;
		}
		if (!found)
			run = 0;
		if ((e[11] & 0x3F) == ATTR_LFN || (e[11] & ATTR_VOLUME))
			continue;
		if (ig && (i >= ig[0] && i <= ig[1] || i >= ig[2] && i <= ig[3]))
			continue;
		if (kind)
			pc_tailmark(e, sn, blen, map);
		else if (bcmp((caddr_t)e, (caddr_t)sn, 11) == 0) {
			error = EEXIST;
			goto out;
		}
	}
	if (!found) {
		/* i entries in all, the last run of them free: more room */
		if (dp->pn_clus == 0) {
			error = ENOSPC;		/* the FAT12/16 root is full */
			goto out;
		}
		if (run == 0)
			runstart = i;
		while (i - runstart < need) {
			if (error = pc_extendto(dp, i / per, &c))
				goto out;
			pc_zerocl(pm, c);
			i += per;
		}
		fidx = runstart;
	}
	if (kind) {
		for (n = 1; n < NTAIL && (map[n >> 3] & (1 << (n & 7))); n++)
			;
		if (n >= NTAIL) {
			error = ENOSPC;
			goto out;
		}
		pc_alias(sn, blen, n, e);
		bcopy((caddr_t)e, (caddr_t)sn, 11);
	}
	/* the long name, last piece first, then the 8.3 entry */
	sum = lfnsum(sn);
	for (k = 0; k < need - 1; k++) {
		seq = need - 1 - k;
		bzero((caddr_t)e, 32);
		e[0] = seq | (k == 0 ? 0x40 : 0);
		e[11] = ATTR_LFN;
		e[13] = sum;
		pos = (seq - 1) * 13;
		for (j = 0; j < 13; j++)
			put16(e + lfnpos[j], pos + j < len ? (u_char)nm[pos + j] :
			    pos + j == len ? 0 : 0xFFFF);
		if (error = pc_dirent(dp, fidx + k, (u_char *)0, &slot))
			goto out;
		if (error = pc_writeslot(pm, slot, e))
			goto out;
	}
	bcopy((caddr_t)sn, (caddr_t)proto, 11);
	proto[12] = nt;
	if (error = pc_dirent(dp, fidx + need - 1, (u_char *)0, &slot))
		goto out;
	if (error = pc_writeslot(pm, slot, proto))
		goto out;
	*slotp = slot;
	/* the end mark was used: keep one after the new entries */
	if (endmark >= 0 && fidx + need > endmark &&
	    pc_dirent(dp, fidx + need, e, &slot) == 0 && e[0] != 0) {
		bzero((caddr_t)e, 32);
		error = pc_writeslot(pm, slot, e);
	}
out:
	if (map)
		kmem_free(map, NTAIL / 8);
	return error;
}

/* a 32-byte entry for something new, stamped now */
static void
pc_proto(pm, e, attr, clus)
	struct pcmnt *pm;
	u_char *e;
	int attr;
	u_long clus;
{
	u_short date, time;

	bzero((caddr_t)e, 32);
	e[11] = attr;
	pc_dostime(pm, hrestime.tv_sec, &date, &time);
	put16(e + 14, time); put16(e + 16, date);	/* made */
	put16(e + 18, date);				/* read */
	put16(e + 22, time); put16(e + 24, date);	/* written */
	setentclus(pm, e, clus);
}

/* write a file node's size, first cluster, time and attributes back to
 * its directory entry */
static int
pc_update(pn)
	struct pcnode *pn;
{
	struct pcmnt *pm = pn->pn_pm;
	u_char e[32];
	u_long slot = pn->pn_key & ~PN_FILEKEY;
	int error;

	if ((pn->pn_flag & PN_GONE) || !(pn->pn_key & PN_FILEKEY))
		return 0;
	if (error = pc_readslot(pm, slot, e))
		return error;
	e[11] = pn->pn_attr;
	put16(e + 22, pn->pn_time); put16(e + 24, pn->pn_date);
	setentclus(pm, e, pn->pn_clus);
	put32(e + 28, pn->pn_size);
	return pc_writeslot(pm, slot, e);
}

/* the file was changed just now */
static void
pc_modified(pn)
	struct pcnode *pn;
{
	pc_dostime(pn->pn_pm, hrestime.tv_sec, &pn->pn_date, &pn->pn_time);
	pn->pn_attr |= ATTR_ARCH;
}

/* zero bytes from..to of file pn, whose clusters are there */
static int
pc_zerorange(pn, from, to)
	struct pcnode *pn;
	u_long from, to;
{
	struct pcmnt *pm = pn->pn_pm;
	struct buf *bp;
	u_long c, co, bo, n;
	daddr_t blk;
	int error;

	while (from < to) {
		if (error = pc_clusterof(pn, from / pm->pm_clsize, &c))
			return error;
		if (c == 0)
			return EIO;
		co = from % pm->pm_clsize;
		blk = pm->pm_pstart + CLBLK(pm, c) + (co >> 9);
		bo = co & 511;
		n = 512 - bo;
		if (n > to - from)
			n = to - from;
		if (bo == 0 && n == 512) {
			bp = getblk(pm->pm_dev, blk, 512);
			clrbuf(bp);
		} else {
			bp = bread(pm->pm_dev, blk, 512);
			if (bp->b_flags & B_ERROR) {
				error = geterror(bp);
				brelse(bp);
				return error ? error : EIO;
			}
			bzero(bp->b_un.b_addr + bo, n);
		}
		bdwrite(bp);
		from += n;
	}
	return 0;
}

/* make file pn size bytes long: longer with zeros, or cut short */
static int
pc_setsize(pn, size)
	struct pcnode *pn;
	u_long size;
{
	struct pcmnt *pm = pn->pn_pm;
	u_long old = pn->pn_size, keep, c, next;
	int error;

	if (size > old) {
		if (error = pc_extendto(pn, (size - 1) / pm->pm_clsize, &c))
			return error;
		pn->pn_size = size;
		return pc_zerorange(pn, old, size);
	}
	keep = (size + pm->pm_clsize - 1) / pm->pm_clsize;
	pn->pn_lastcl = 0;
	if (keep == 0) {
		c = pn->pn_clus;
		pn->pn_clus = 0;
		pn->pn_size = 0;
		return pc_freechain(pm, c);
	}
	pn->pn_size = size;
	if (error = pc_clusterof(pn, keep - 1, &c))
		return error;
	pn->pn_lastcl = 0;
	if (c == 0)
		return 0;		/* the chain was shorter than the size */
	if (error = pc_fatent(pm, c, &next))
		return error;
	if (ISEOC(next))
		return 0;
	if (error = pc_fatput(pm, c, EOC))
		return error;
	return pc_freechain(pm, next);
}

/* ---- vfs operations ---- */

static int
pc_mount(vfsp, mvp, uap, cr)
	struct vfs *vfsp;
	struct vnode *mvp;
	struct mounta *uap;
	struct cred *cr;
{
	struct pcfs_args args;
	struct vnode *bvp, *devvp;
	struct pcmnt *pm;
	dev_t dev;
	u_long start = 0;
	int gem = 0, clean, error, ro = (uap->flags & MS_RDONLY) != 0,
	    oflag = ro ? FREAD : FREAD | FWRITE;

	if (!suser(cr))
		return EPERM;
	if (mvp->v_type != VDIR)
		return ENOTDIR;
	if (uap->flags & MS_REMOUNT)
		return EINVAL;
	if (mvp->v_count != 1 || (mvp->v_flag & VROOT))
		return EBUSY;
	args.part = 0;
	args.tzoff = 0;
	args.flags = 0;
	if ((uap->flags & MS_DATA) && uap->datalen > 0) {
		if (copyin(uap->dataptr, (caddr_t)&args,
		    uap->datalen < sizeof args ? uap->datalen : sizeof args))
			return EFAULT;
	}
	if (args.part <= 0)
		args.part = 1;
	if (error = lookupname(uap->spec, UIO_USERSPACE, FOLLOW, NULLVPP, &bvp))
		return error;
	if (bvp->v_type != VBLK) {
		VN_RELE(bvp);
		return ENOTBLK;
	}
	dev = bvp->v_rdev;
	VN_RELE(bvp);
	if (getmajor(dev) >= bdevcnt)
		return ENXIO;
	devvp = makespecvp(dev, VBLK);
	if (error = VOP_OPEN(&devvp, oflag, cr)) {
		VN_RELE(devvp);
		return error;
	}
	binval(dev);
	pm = (struct pcmnt *)kmem_zalloc(sizeof *pm, KM_SLEEP);
	pm->pm_vfs = vfsp;
	pm->pm_devvp = devvp;
	pm->pm_dev = dev;
	pm->pm_ro = ro;
	pm->pm_oflag = oflag;
	if ((error = pc_findpart(dev, args.part, &start, &gem)) == 0) {
		/* the disk may be mounted already: only as other pcfs
		 * partitions of it */
		struct vfs *v;

		for (v = rootvfs; v; v = v->vfs_next)
			if (v->vfs_dev == dev && (v->vfs_fstype != pcfstype ||
			    ((struct pcmnt *)v->vfs_data)->pm_pstart == start)) {
				error = EBUSY;
				break;
			}
	}
	if (!error) {
		pm->pm_pstart = start;
		pm->pm_part = args.part;
		pm->pm_tzoff = args.tzoff;
		error = pc_readbpb(pm, gem);
	}
	if (!error && (error = pc_getmark(pm, &clean)) == 0) {
		pm->pm_nomark = clean < 0;
		pm->pm_wasdirty = clean == 0;
		if (clean == 0) {
			pm->pm_free = -1;
			cmn_err(CE_CONT, "pcfs: the FAT volume on device %d,%d "
			    "was not unmounted cleanly%s\n", getmajor(dev),
			    getminor(dev), ro ? "" :
			    (args.flags & PCFS_FORCE) ? "; writing to it as asked" :
			    "; not mounted read-write");
			if (!ro && !(args.flags & PCFS_FORCE))
				error = EBADMSG;
		}
	}
	if (error) {
		kmem_free(pm, sizeof *pm);
		(void) VOP_CLOSE(devvp, oflag, 1, 0, cr);
		VN_RELE(devvp);
		binval(dev);
		return error;
	}
	pm->pm_run = (struct buf *)kmem_zalloc(sizeof(struct buf), KM_SLEEP);
	pm->pm_run->b_un.b_addr = (caddr_t)kmem_alloc(PC_RUN * 512, KM_SLEEP);
	pm->pm_run->b_bufsize = PC_RUN * 512;
	vfsp->vfs_data = (caddr_t)pm;
	vfsp->vfs_flag |= VFS_NOTRUNC;
	if (ro)
		vfsp->vfs_flag |= VFS_RDONLY;
	vfsp->vfs_bsize = pm->pm_clsize;
	vfsp->vfs_dev = dev;
	vfsp->vfs_fstype = pcfstype;
	vfsp->vfs_fsid.val[0] = dev;
	vfsp->vfs_fsid.val[1] = pcfstype | (args.part << 8);
	pm->pm_root = pc_getnode(pm, (u_long)0, pm->pm_rootclus, (u_long)0,
	    ATTR_DIR, 0, 0, (u_long)ROOTINO);
	pm->pm_root->pn_vnode.v_flag |= VROOT;
	return 0;
}

/* count the free clusters, once. A FAT16 or FAT32 is read in runs and
 * counted in the run's own buffer (one entry at a time through the cache is
 * minutes of processor time for a 16 GB stick), and everything else gets a
 * turn after each run: a USB transfer keeps the processor to itself */
static int
pc_countfree(pm)
	struct pcmnt *pm;
{
	u_long c, end, v, blk, nblk, k;
	long n = 0;
	int error;

	if (pm->pm_free >= 0)
		return 0;
	end = pm->pm_nclust + 2;
	if (pm->pm_fat == 12) {
		for (c = 2; c < end; c++) {
			if (error = pc_fatget(pm, c, &v))
				return error;
			if (v == 0)
				n++;
		}
		pm->pm_free = n;
		return 0;
	}
	bflush(pm->pm_dev);		/* what the cache has, on the disk */
	bdwait();
	for (c = 0, blk = 0; c < end; blk += nblk) {
		nblk = pm->pm_fatblks - blk;
		if (nblk > PC_RUN)
			nblk = PC_RUN;
		if (nblk == 0)
			return EIO;
		if (error = pc_run(pm, (daddr_t)(pm->pm_pstart + pm->pm_fatblk + blk),
		    nblk, B_READ))
			return error;
		if (pm->pm_fat == 32) {
			u_long *lp = (u_long *)pm->pm_run->b_un.b_addr;

			/* little endian: the top four bits are not the entry's */
			for (k = nblk * 128; k != 0 && c < end; k--, c++)
				if ((*lp++ & 0xFFFFFF0F) == 0 && c >= 2)
					n++;
		} else {
			u_short *sp = (u_short *)pm->pm_run->b_un.b_addr;

			for (k = nblk * 256; k != 0 && c < end; k--, c++)
				if (*sp++ == 0 && c >= 2)
					n++;
		}
		delay(1);
	}
	pm->pm_free = n;
	return 0;
}

static int
pc_unmount(vfsp, cr)
	struct vfs *vfsp;
	struct cred *cr;
{
	struct pcmnt *pm = (struct pcmnt *)vfsp->vfs_data;
	struct pcnode *rp = pm->pm_root;
	u_char b[4];

	if (!suser(cr))
		return EPERM;
	if (pm->pm_nodes != rp || rp->pn_next || rp->pn_vnode.v_count > 1)
		return EBUSY;
	if (pm->pm_changed && pm->pm_fsinfo && pc_countfree(pm) == 0) {
		put32(b, (u_long)pm->pm_free);
		(void) pc_write(pm, pm->pm_fsinfo, 488, b, 4);
		put32(b, (u_long)pm->pm_rotor);
		(void) pc_write(pm, pm->pm_fsinfo, 492, b, 4);
	}
	pc_freenode(rp);
	if (!pm->pm_ro) {
		pc_clean(pm);
		bdwait();
	}
	(void) VOP_CLOSE(pm->pm_devvp, pm->pm_oflag, 1, 0, cr);
	VN_RELE(pm->pm_devvp);
	binval(pm->pm_dev);
	kmem_free(pm->pm_run->b_un.b_addr, PC_RUN * 512);
	kmem_free(pm->pm_run, sizeof(struct buf));
	kmem_free(pm, sizeof *pm);
	vfsp->vfs_data = 0;
	return 0;
}

static int
pc_root(vfsp, vpp)
	struct vfs *vfsp;
	struct vnode **vpp;
{
	struct pcmnt *pm = (struct pcmnt *)vfsp->vfs_data;

	VN_HOLD(&pm->pm_root->pn_vnode);
	*vpp = &pm->pm_root->pn_vnode;
	return 0;
}

static int
pc_statvfs(vfsp, sp)
	struct vfs *vfsp;
	struct statvfs *sp;
{
	struct pcmnt *pm = (struct pcmnt *)vfsp->vfs_data;
	int error;

	pc_lock(pm);
	error = pc_countfree(pm);
	pc_unlock(pm);
	if (error)
		return error;
	bzero((caddr_t)sp, sizeof *sp);
	sp->f_bsize = pm->pm_clsize;
	sp->f_frsize = pm->pm_clsize;
	sp->f_blocks = pm->pm_nclust;
	/* the count may come from another system: never more than there are */
	sp->f_bfree = (u_long)pm->pm_free > pm->pm_nclust ? pm->pm_nclust : pm->pm_free;
	sp->f_bavail = sp->f_bfree;
	sp->f_files = -1;
	sp->f_ffree = -1;
	sp->f_favail = -1;
	sp->f_fsid = pm->pm_dev;
	strcpy(sp->f_basetype, "pcfs");
	sp->f_flag = (pm->pm_ro ? ST_RDONLY : 0) | ST_NOTRUNC;
	sp->f_namemax = 255;
	sp->f_fstr[0] = 'F'; sp->f_fstr[1] = 'A'; sp->f_fstr[2] = 'T';
	sp->f_fstr[3] = '0' + pm->pm_fat / 10;
	sp->f_fstr[4] = '0' + pm->pm_fat % 10;
	return 0;
}

/* sync(2): every operation has already handed its blocks on, so this
 * only repeats that; vfsp is null for "all of this type" */
static int
pc_sync(vfsp, flag, cr)
	struct vfs *vfsp;
	int flag;
	struct cred *cr;
{
	struct vfs *v;
	struct pcmnt *pm;

	for (v = rootvfs; v; v = v->vfs_next) {
		if (v->vfs_fstype != pcfstype || !v->vfs_data ||
		    vfsp && v != vfsp)
			continue;
		pm = (struct pcmnt *)v->vfs_data;
		if (pm->pm_ro)
			continue;
		/* nothing in flight: the volume is consistent, and marked
		 * so, in case it is never unmounted (a power switch) */
		if (pm->pm_mark && !pm->pm_locked) {
			pc_lock(pm);
			pc_clean(pm);
			pc_unlock(pm);
		} else
			bflush(v->vfs_dev);
	}
	return 0;
}

struct vfsops pcvfsops = {
	pc_mount, pc_unmount, pc_root, pc_statvfs, pc_sync,
	fs_nosys, fs_nosys, fs_nosys
};

/* cunix's vfssw row for pcfs calls this at boot */
int
pcinit(vswp, fstype)
	struct vfssw *vswp;
	int fstype;
{
	vswp->vsw_vfsops = &pcvfsops;
	pcfstype = fstype;
	cmn_err(CE_CONT, "%s\n", PCFS_VERSION);
	return 0;
}

/* ---- vnode operations ---- */

static int
pc_zero()
{
	return 0;
}

/* hard and symbolic links: FAT has neither */
static int
pc_nolink(vp)
	struct vnode *vp;
{
	return VTOPN(vp)->pn_pm->pm_ro ? EROFS : ENOSYS;
}

static int
pc_open(vpp, flag, cr)
	struct vnode **vpp;
	int flag;
	struct cred *cr;
{
	return ((flag & FWRITE) && VTOPN(*vpp)->pn_pm->pm_ro) ? EROFS : 0;
}

static int
pc_close(vp, flag, count, off, cr)
	struct vnode *vp;
	int flag, count;
	off_t off;
	struct cred *cr;
{
	return 0;
}

static int
pc_rd(vp, uiop, ioflag, cr)
	struct vnode *vp;
	struct uio *uiop;
	int ioflag;
	struct cred *cr;
{
	struct pcnode *pn = VTOPN(vp);
	struct pcmnt *pm = pn->pn_pm;
	u_long off, n, c, co, bo, want, have, cc, next;
	struct buf *bp;
	daddr_t blk;
	int error = 0;

	if (vp->v_type == VDIR)
		return EISDIR;
	if (uiop->uio_offset < 0)
		return EINVAL;
	pc_lock(pm);
	while (uiop->uio_resid > 0 && (u_long)uiop->uio_offset < pn->pn_size) {
		off = uiop->uio_offset;
		if (error = pc_clusterof(pn, off / pm->pm_clsize, &c))
			break;
		if (c == 0) {
			error = EIO;		/* chain shorter than the size */
			break;
		}
		co = off % pm->pm_clsize;
		/* one 512-byte block at a time, straight from its buffer */
		bo = co & 511;
		n = 512 - bo;
		if (n > pn->pn_size - off)
			n = pn->pn_size - off;
		if (n > uiop->uio_resid)
			n = uiop->uio_resid;
		blk = pm->pm_pstart + CLBLK(pm, c) + (co >> 9);
		/* what this read wants, or 8 KB when it goes on where the
		 * last one ended, as far as it lies together on the disk */
		if (blk >= pm->pm_rablk && blk < pm->pm_rablk + pm->pm_ran) {
			/* read ahead already: all there is of this cluster */
			n = (pm->pm_rablk + pm->pm_ran - blk) * 512 - bo;
			if (n > pm->pm_clsize - co)
				n = pm->pm_clsize - co;
			if (n > pn->pn_size - off)
				n = pn->pn_size - off;
			if (n > uiop->uio_resid)
				n = uiop->uio_resid;
			pn->pn_rdend = off + n;
			if (error = uiomove(pm->pm_run->b_un.b_addr +
			    (blk - pm->pm_rablk) * 512 + bo, (long)n, UIO_READ, uiop))
				break;
			continue;
		}
		want = off == pn->pn_rdend ? PC_RUN : (bo + uiop->uio_resid + 511) >> 9;
		have = (pn->pn_size - (off - bo) + 511) >> 9;
		if (want > have)
			want = have;
		if (want > PC_RUN)
			want = PC_RUN;
		if (want > 1 && !incore(pm->pm_dev, blk, 512)) {
			have = pm->pm_clblks - (co >> 9);
			for (cc = c; have < want; cc = next, have += pm->pm_clblks)
				if (pc_fatent(pm, cc, &next) || next != cc + 1)
					break;
			if (want > have)
				want = have;
			/* a file's beginning goes through the cache, so that
			 * a small one is found there the next time; the rest
			 * straight from the volume's buffer, as the cache
			 * costs more time per block than the disk */
			if (off < PC_RUN * 512)
				pc_fill(pm, blk, want);
			else {
				for (have = 1; have < want && !incore(pm->pm_dev, blk + have, 512); have++)
					;
				if (have > 1 && pc_run(pm, blk, have, B_READ) == 0) {
					pm->pm_rablk = blk;
					pm->pm_ran = have;
					continue;
				}
			}
		}
		pn->pn_rdend = off + n;
		bp = bread(pm->pm_dev, blk, 512);
		if (bp->b_flags & B_ERROR) {
			error = geterror(bp);
			brelse(bp);
			if (!error)
				error = EIO;
			break;
		}
		error = uiomove(bp->b_un.b_addr + bo, (long)n, UIO_READ, uiop);
		brelse(bp);
		if (error)
			break;
	}
	pc_unlock(pm);
	return error;
}

static int
pc_wr(vp, uiop, ioflag, cr)
	struct vnode *vp;
	struct uio *uiop;
	int ioflag;
	struct cred *cr;
{
	struct pcnode *pn = VTOPN(vp);
	struct pcmnt *pm = pn->pn_pm;
	u_long off, n, c, co, bo, i;
	struct buf *bp, *b1;
	daddr_t blk;
	int error = 0;

	if (vp->v_type == VDIR)
		return EISDIR;
	if (pm->pm_ro)
		return EROFS;
	pc_lock(pm);
	if (ioflag & IO_APPEND)
		uiop->uio_offset = pn->pn_size;
	if (uiop->uio_offset < 0 || uiop->uio_resid < 0) {
		error = EINVAL;
		goto out;
	}
	if (uiop->uio_resid == 0)
		goto out;
	/* offsets are signed 32-bit here: a file ends below 2 GB */
	if ((u_long)uiop->uio_offset + (u_long)uiop->uio_resid > 0x7FFFFFFF) {
		error = EFBIG;
		goto out;
	}
	pc_dirty(pm);
	if ((u_long)uiop->uio_offset > pn->pn_size &&
	    (error = pc_setsize(pn, (u_long)uiop->uio_offset)))
		goto done;
	while (uiop->uio_resid > 0) {
		off = uiop->uio_offset;
		if (error = pc_extendto(pn, off / pm->pm_clsize, &c))
			break;
		co = off % pm->pm_clsize;
		blk = pm->pm_pstart + CLBLK(pm, c) + (co >> 9);
		bo = co & 511;
		if (bo == 0 && uiop->uio_resid >= 1024 && pm->pm_clblks - (co >> 9) > 1) {
			/* whole blocks: up to 8 KB of this cluster at once */
			n = uiop->uio_resid >> 9;
			if (n > pm->pm_clblks - (co >> 9))
				n = pm->pm_clblks - (co >> 9);
			if (n > PC_RUN)
				n = PC_RUN;
			bp = pm->pm_run;
			if (!(error = uiomove(bp->b_un.b_addr, (long)(n * 512), UIO_WRITE, uiop))) {
				/* a cached copy gets the new data too, and is
				 * written again after */
				for (i = 0; i < n; i++)
					if (incore(pm->pm_dev, blk + i, 512)) {
						b1 = getblk(pm->pm_dev, blk + i, 512);
						bcopy(bp->b_un.b_addr + i * 512, b1->b_un.b_addr, 512);
						bdwrite(b1);
					}
				error = pc_run(pm, blk, n, B_WRITE);
			}
			if (error)
				break;
			n *= 512;
			if (off + n > pn->pn_size)
				pn->pn_size = off + n;
			continue;
		}
		n = 512 - bo;
		if (n > uiop->uio_resid)
			n = uiop->uio_resid;
		if (n == 512)
			bp = getblk(pm->pm_dev, blk, 512);
		else {
			bp = bread(pm->pm_dev, blk, 512);
			if (bp->b_flags & B_ERROR) {
				error = geterror(bp);
				brelse(bp);
				if (!error)
					error = EIO;
				break;
			}
		}
		if (error = uiomove(bp->b_un.b_addr + bo, (long)n, UIO_WRITE, uiop)) {
			/* a block from getblk holds no data yet: do not
			 * leave it looking valid */
			bp->b_flags |= B_STALE | B_AGE;
			brelse(bp);
			break;
		}
		bdwrite(bp);
		if (off + n > pn->pn_size)
			pn->pn_size = off + n;
	}
done:
	pc_modified(pn);
	(void) pc_update(pn);
	pc_flush(pm);
out:
	pc_unlock(pm);
	return error;
}

static int
pc_ioctl()
{
	return ENOTTY;
}

static int
pc_getattr(vp, vap, flags, cr)
	struct vnode *vp;
	struct vattr *vap;
	int flags;
	struct cred *cr;
{
	struct pcnode *pn = VTOPN(vp);
	struct pcmnt *pm = pn->pn_pm;
	long t = pc_unixtime(pn->pn_date, pn->pn_time);
	int w = (pm->pm_ro || (pn->pn_attr & ATTR_RO)) ? 0 : 0200;

	if (t)
		t += pm->pm_tzoff;

	vap->va_type = vp->v_type;
	vap->va_mode = ((vp->v_type == VDIR) ? 0555 : 0444) | w;
	vap->va_uid = 0;
	vap->va_gid = 0;
	vap->va_fsid = pm->pm_dev;
	vap->va_nodeid = pn->pn_ino;
	vap->va_nlink = (vp->v_type == VDIR) ? 2 : 1;
	vap->va_size0 = 0;
	vap->va_size = pn->pn_size;
	vap->va_atime.tv_sec = vap->va_mtime.tv_sec = vap->va_ctime.tv_sec = t;
	vap->va_atime.tv_nsec = vap->va_mtime.tv_nsec = vap->va_ctime.tv_nsec = 0;
	vap->va_rdev = 0;
	vap->va_blksize = pm->pm_clsize;
	vap->va_nblocks = (pn->pn_size + pm->pm_clsize - 1) / pm->pm_clsize *
	    (pm->pm_clsize / 512);
	vap->va_vcode = 0;
	return 0;
}

/* size, the read-only bit (from the owner's write permission) and the
 * time of a file. Owners do not exist here: chown is taken and ignored,
 * so that cp -p and tar work */
static int
pc_setattr(vp, vap, flags, cr)
	struct vnode *vp;
	struct vattr *vap;
	int flags;
	struct cred *cr;
{
	struct pcnode *pn = VTOPN(vp);
	struct pcmnt *pm = pn->pn_pm;
	long mask = vap->va_mask;
	int error = 0;

	if (pm->pm_ro)
		return EROFS;
	if (mask & AT_NOSET)
		return EINVAL;
	if (cr->cr_uid != 0)
		return EPERM;
	if (vp->v_type == VDIR)
		return (mask & AT_SIZE) ? EISDIR : 0;
	pc_lock(pm);
	if (mask & AT_SIZE) {
		if (vap->va_size > 0x7FFFFFFF)
			error = EFBIG;
		else
			error = pc_setsize(pn, vap->va_size);
		pc_modified(pn);
	}
	if (mask & AT_MODE) {
		if (vap->va_mode & 0200)
			pn->pn_attr &= ~ATTR_RO;
		else
			pn->pn_attr |= ATTR_RO;
	}
	if (mask & AT_MTIME)
		pc_dostime(pm, vap->va_mtime.tv_sec, &pn->pn_date, &pn->pn_time);
	if (mask & (AT_SIZE | AT_MODE | AT_MTIME)) {
		(void) pc_update(pn);
		pc_flush(pm);
	}
	pc_unlock(pm);
	return error;
}

/* fcntl F_FREESP, which is how ftruncate arrives: only "from here to the
 * end of the file" */
static int
pc_space(vp, cmd, bfp, flag, offset, cr)
	struct vnode *vp;
	int cmd;
	struct flock *bfp;
	int flag;
	off_t offset;
	struct cred *cr;
{
	struct vattr va;
	int error;

	if (cmd != F_FREESP)
		return EINVAL;
	if (error = convoff(vp, bfp, 0, offset))
		return error;
	if (bfp->l_len != 0 || bfp->l_start < 0)
		return EINVAL;
	va.va_mask = AT_SIZE;
	va.va_size = bfp->l_start;
	return pc_setattr(vp, &va, 0, cr);
}

static int
pc_access(vp, mode, flags, cr)
	struct vnode *vp;
	int mode, flags;
	struct cred *cr;
{
	if (mode & VWRITE) {
		if (VTOPN(vp)->pn_pm->pm_ro)
			return EROFS;
		if (cr->cr_uid != 0)
			return EACCES;
	}
	if ((mode & VEXEC) && vp->v_type != VDIR)
		return EACCES;
	return 0;
}

static int
pc_lookup(dvp, nm, vpp, pnp, flags, rdir, cr)
	struct vnode *dvp;
	char *nm;
	struct vnode **vpp;
	struct pathname *pnp;
	int flags;
	struct vnode *rdir;
	struct cred *cr;
{
	struct pcnode *dp = VTOPN(dvp), *pn;
	struct pcmnt *pm = dp->pn_pm;
	struct pcscan *s;
	int error;

	if (dvp->v_type != VDIR)
		return ENOTDIR;
	if (nm[0] == 0 || nm[0] == '.' && nm[1] == 0) {
		VN_HOLD(dvp);
		*vpp = dvp;
		return 0;
	}
	s = (struct pcscan *)kmem_alloc(sizeof *s, KM_SLEEP);
	pc_lock(pm);
	if (nm[0] == '.' && nm[1] == '.' && nm[2] == 0) {
		if (dp == pm->pm_root) {
			VN_HOLD(dvp);
			*vpp = dvp;
			error = 0;
		} else if ((error = pc_dirent(dp, (u_long)1, s->ent, &s->slot)) == 0) {
			error = pc_dirnode(pm, entclus(pm, s->ent), &pn);
			if (!error)
				*vpp = &pn->pn_vnode;
		}
	} else if ((error = pc_find(dp, nm, s)) == 0 &&
	    (error = pc_entnode(pm, s, &pn)) == 0)
		*vpp = &pn->pn_vnode;
	pc_unlock(pm);
	kmem_free(s, sizeof *s);
	return error;
}

static int
dotname(nm)
	char *nm;
{
	return nm[0] == 0 || nm[0] == '.' && (nm[1] == 0 || nm[1] == '.' && nm[2] == 0);
}

static int
pc_create(dvp, nm, vap, excl, mode, vpp, cr)
	struct vnode *dvp;
	char *nm;
	struct vattr *vap;
	int excl, mode;
	struct vnode **vpp;
	struct cred *cr;
{
	struct pcnode *dp = VTOPN(dvp), *pn;
	struct pcmnt *pm = dp->pn_pm;
	struct pcscan *s;
	u_char e[32];
	u_long slot;
	int error;

	if (pm->pm_ro)
		return EROFS;
	if (dotname(nm))
		return EISDIR;
	s = (struct pcscan *)kmem_alloc(sizeof *s, KM_SLEEP);
	pc_lock(pm);
	if ((error = pc_find(dp, nm, s)) == 0) {
		if (excl == EXCL)
			error = EEXIST;
		else if ((s->ent[11] & ATTR_DIR) && (mode & VWRITE))
			error = EISDIR;
		else if ((error = pc_entnode(pm, s, &pn)) == 0) {
			if (!(s->ent[11] & ATTR_DIR) && (vap->va_mask & AT_SIZE) &&
			    vap->va_size == 0 && (pn->pn_size || pn->pn_clus)) {
				error = pc_setsize(pn, (u_long)0);
				pc_modified(pn);
				(void) pc_update(pn);
				pc_flush(pm);
			}
			*vpp = &pn->pn_vnode;	/* held even on error: see below */
			if (error) {
				pc_unlock(pm);
				VN_RELE(&pn->pn_vnode);
				kmem_free(s, sizeof *s);
				return error;
			}
		}
	} else if (error == ENOENT) {
		if (vap->va_type != VREG)
			error = EINVAL;		/* no devices or pipes on FAT */
		else if (cr->cr_uid != 0)
			error = EACCES;
		else {
			pc_proto(pm, e, ATTR_ARCH | ((vap->va_mode & 0200) ? 0 : ATTR_RO),
			    (u_long)0);
			if ((error = pc_newent(dp, nm, e, (u_long *)0, &slot)) == 0) {
				pn = pc_getnode(pm, slot | PN_FILEKEY, (u_long)0,
				    (u_long)0, e[11], le16(e + 24), le16(e + 22),
				    FILEINO(slot));
				*vpp = &pn->pn_vnode;
			}
			pc_flush(pm);
		}
	}
	pc_unlock(pm);
	kmem_free(s, sizeof *s);
	return error;
}

/* take a file's entries away; its clusters go now, or on the last close
 * if it is open */
static int
pc_dropfile(dp, s)
	struct pcnode *dp;
	struct pcscan *s;
{
	struct pcmnt *pm = dp->pn_pm;
	struct pcnode *pn;
	int error;

	if (error = pc_delents(dp, s->first, s->idx))
		return error;
	if (pn = pc_active(pm, s->slot | PN_FILEKEY)) {
		pn->pn_flag |= PN_GONE;
		pn->pn_key = PN_GONEKEY | (pm->pm_goneseq++ & 0x0FFFFFFF);
		return 0;
	}
	return pc_freechain(pm, entclus(pm, s->ent));
}

static int
pc_remove(dvp, nm, cr)
	struct vnode *dvp;
	char *nm;
	struct cred *cr;
{
	struct pcnode *dp = VTOPN(dvp);
	struct pcmnt *pm = dp->pn_pm;
	struct pcscan *s;
	int error;

	if (pm->pm_ro)
		return EROFS;
	if (cr->cr_uid != 0)
		return EACCES;
	if (dotname(nm))
		return EPERM;
	s = (struct pcscan *)kmem_alloc(sizeof *s, KM_SLEEP);
	pc_lock(pm);
	if ((error = pc_find(dp, nm, s)) == 0) {
		if (s->ent[11] & ATTR_DIR)
			error = EPERM;
		else
			error = pc_dropfile(dp, s);
		pc_flush(pm);
	}
	pc_unlock(pm);
	kmem_free(s, sizeof *s);
	return error;
}

/* is the directory with first cluster c empty? */
static int
pc_dirempty(pm, c)
	struct pcmnt *pm;
	u_long c;
{
	struct pcnode *cn;
	struct pcscan *s;
	u_long i = 0;
	int error;

	if (error = pc_dirnode(pm, c, &cn))
		return error;
	s = (struct pcscan *)kmem_alloc(sizeof *s, KM_SLEEP);
	while ((error = pc_nextent(cn, &i, s)) == 0)
		if (s->ent[0] != '.') {
			error = EEXIST;
			break;
		}
	if (error == ENOENT)
		error = 0;
	kmem_free(s, sizeof *s);
	VN_RELE(&cn->pn_vnode);
	return error;
}

/* take an empty, unused directory away */
static int
pc_dropdir(dp, s)
	struct pcnode *dp;
	struct pcscan *s;
{
	struct pcmnt *pm = dp->pn_pm;
	u_long c = entclus(pm, s->ent);
	int error;

	if (c < 2)
		return pc_delents(dp, s->first, s->idx);
	if (pc_active(pm, c))
		return EBUSY;		/* open, or somebody's current directory */
	if (error = pc_dirempty(pm, c))
		return error;
	if (error = pc_delents(dp, s->first, s->idx))
		return error;
	return pc_freechain(pm, c);
}

static int
pc_rmdir(dvp, nm, cdir, cr)
	struct vnode *dvp;
	char *nm;
	struct vnode *cdir;
	struct cred *cr;
{
	struct pcnode *dp = VTOPN(dvp);
	struct pcmnt *pm = dp->pn_pm;
	struct pcscan *s;
	int error;

	if (pm->pm_ro)
		return EROFS;
	if (cr->cr_uid != 0)
		return EACCES;
	if (dotname(nm))
		return EINVAL;
	s = (struct pcscan *)kmem_alloc(sizeof *s, KM_SLEEP);
	pc_lock(pm);
	if ((error = pc_find(dp, nm, s)) == 0) {
		if (!(s->ent[11] & ATTR_DIR))
			error = ENOTDIR;
		else
			error = pc_dropdir(dp, s);
		pc_flush(pm);
	}
	pc_unlock(pm);
	kmem_free(s, sizeof *s);
	return error;
}

static int
pc_mkdir(dvp, nm, vap, vpp, cr)
	struct vnode *dvp;
	char *nm;
	struct vattr *vap;
	struct vnode **vpp;
	struct cred *cr;
{
	struct pcnode *dp = VTOPN(dvp), *pn;
	struct pcmnt *pm = dp->pn_pm;
	struct pcscan *s;
	u_char e[32], d[32];
	u_long c, slot;
	int i, error;

	if (pm->pm_ro)
		return EROFS;
	if (cr->cr_uid != 0)
		return EACCES;
	if (dotname(nm))
		return EEXIST;
	s = (struct pcscan *)kmem_alloc(sizeof *s, KM_SLEEP);
	pc_lock(pm);
	if ((error = pc_find(dp, nm, s)) == 0)
		error = EEXIST;
	else if (error == ENOENT && (error = pc_alloc(pm, (u_long)0, &c)) == 0) {
		pc_zerocl(pm, c);
		pc_proto(pm, e, ATTR_DIR, c);
		/* "." and "..": ".." of a folder in the root says cluster 0 */
		bcopy((caddr_t)e, (caddr_t)d, 32);
		for (i = 0; i < 11; i++)
			d[i] = ' ';
		d[0] = '.';
		error = pc_writeslot(pm, CLBLK(pm, c) * 16, d);
		d[1] = '.';
		setentclus(pm, d, dp == pm->pm_root ? (u_long)0 : dp->pn_clus);
		if (!error)
			error = pc_writeslot(pm, CLBLK(pm, c) * 16 + 1, d);
		if (!error)
			error = pc_newent(dp, nm, e, (u_long *)0, &slot);
		if (error)
			(void) pc_freechain(pm, c);
		else {
			pn = pc_getnode(pm, c, c, (u_long)0, ATTR_DIR, le16(e + 24),
			    le16(e + 22), DIRINO(c));
			*vpp = &pn->pn_vnode;
		}
		pc_flush(pm);
	}
	pc_unlock(pm);
	kmem_free(s, sizeof *s);
	return error;
}

/* is directory tp the directory with first cluster c, or inside it? */
static int
pc_inside(tp, c)
	struct pcnode *tp;
	u_long c;
{
	struct pcmnt *pm = tp->pn_pm;
	struct pcnode *cur = tp, *up;
	u_char e[32];
	u_long slot;
	int n, error = 0;

	VN_HOLD(&cur->pn_vnode);
	for (n = 0; cur != pm->pm_root; n++) {
		if (cur->pn_clus == c || n > 1000) {
			error = EINVAL;
			break;
		}
		if (error = pc_dirent(cur, (u_long)1, e, &slot))
			break;
		if (error = pc_dirnode(pm, entclus(pm, e), &up))
			break;
		VN_RELE(&cur->pn_vnode);
		cur = up;
	}
	VN_RELE(&cur->pn_vnode);
	return error;
}

static int
pc_rename(fdvp, fnm, tdvp, tnm, cr)
	struct vnode *fdvp, *tdvp;
	char *fnm, *tnm;
	struct cred *cr;
{
	struct pcnode *fdp = VTOPN(fdvp), *tdp, *pn;
	struct pcmnt *pm = fdp->pn_pm;
	struct pcscan *s, *t;
	u_char e[32], d[32];
	u_long ig[4], slot, c;
	int error, isdir, have;

	if (pm->pm_ro)
		return EROFS;
	if (tdvp->v_op != &pcvnodeops || VTOPN(tdvp)->pn_pm != pm)
		return EXDEV;
	if (cr->cr_uid != 0)
		return EACCES;
	if (dotname(fnm) || dotname(tnm))
		return EINVAL;
	tdp = VTOPN(tdvp);
	s = (struct pcscan *)kmem_alloc(sizeof *s, KM_SLEEP);
	t = (struct pcscan *)kmem_alloc(sizeof *t, KM_SLEEP);
	pc_lock(pm);
	if (error = pc_find(fdp, fnm, s))
		goto out;
	isdir = (s->ent[11] & ATTR_DIR) != 0;
	c = entclus(pm, s->ent);
	if (isdir && tdp != fdp && (error = pc_inside(tdp, c)))
		goto out;
	ig[0] = ig[2] = 1; ig[1] = ig[3] = 0;		/* nothing */
	if (tdp == fdp) {
		ig[0] = s->first; ig[1] = s->idx;
	}
	error = pc_find(tdp, tnm, t);
	if (error && error != ENOENT)
		goto out;
	have = !error && !(tdp == fdp && t->slot == s->slot);
	if (!error && !have && strcmp(fnm, tnm) == 0) {
		error = 0;			/* onto itself */
		goto out;
	}
	if (have) {
		/* the name is taken: a file gives way to a file, an empty
		 * folder to a folder */
		if (t->ent[11] & ATTR_DIR) {
			if (!isdir) {
				error = EISDIR;
				goto out;
			}
			if (entclus(pm, t->ent) >= 2) {
				if (pc_active(pm, entclus(pm, t->ent))) {
					error = EBUSY;
					goto out;
				}
				if (error = pc_dirempty(pm, entclus(pm, t->ent)))
					goto out;
			}
		} else if (isdir) {
			error = ENOTDIR;
			goto out;
		}
		ig[2] = t->first; ig[3] = t->idx;
	}
	/* the new entry first, so nothing is lost if there is no room */
	bcopy((caddr_t)s->ent, (caddr_t)e, 32);
	if (error = pc_newent(tdp, tnm, e, ig, &slot))
		goto flush;
	if (have) {
		if (t->ent[11] & ATTR_DIR) {
			if ((error = pc_delents(tdp, t->first, t->idx)) == 0 &&
			    entclus(pm, t->ent) >= 2)
				error = pc_freechain(pm, entclus(pm, t->ent));
		} else
			error = pc_dropfile(tdp, t);
		if (error)
			goto flush;
	}
	if (error = pc_delents(fdp, s->first, s->idx))
		goto flush;
	if (isdir) {
		/* a moved folder's ".." names its new parent */
		if (tdp != fdp && c >= 2 &&
		    pc_readslot(pm, CLBLK(pm, c) * 16 + 1, d) == 0 &&
		    d[0] == '.' && d[1] == '.') {
			setentclus(pm, d, tdp == pm->pm_root ? (u_long)0 : tdp->pn_clus);
			error = pc_writeslot(pm, CLBLK(pm, c) * 16 + 1, d);
		}
	} else if (pn = pc_active(pm, s->slot | PN_FILEKEY)) {
		pn->pn_key = slot | PN_FILEKEY;
		pn->pn_ino = FILEINO(slot);
	}
flush:
	pc_flush(pm);
out:
	pc_unlock(pm);
	kmem_free(t, sizeof *t);
	kmem_free(s, sizeof *s);
	return error;
}

#define	DIRSIZ_(n)	((sizeof(struct dirent) - 1 + (n) + 1 + 3) & ~3)

/*
 * Offsets: the root has no "." or ".." on disk, so its offset is (entry
 * index + 2) * 32, 0 and 32 being the made-up "." and ".."; other
 * directories' offsets are entry index * 32.
 */
static int
pc_readdir(vp, uiop, cr, eofp)
	struct vnode *vp;
	struct uio *uiop;
	struct cred *cr;
	int *eofp;
{
	struct pcnode *dp = VTOPN(vp);
	struct pcmnt *pm = dp->pn_pm;
	struct pcscan *s;
	struct dirent *d;
	char *buf;
	int bufsz, used = 0, len, isroot = (dp == pm->pm_root), error = 0;
	u_long i, idx, ino, next;
	off_t off = uiop->uio_offset;

	if (vp->v_type != VDIR)
		return ENOTDIR;
	if (off < 0 || (off & 31))
		return EINVAL;
	bufsz = uiop->uio_resid < 4096 ? uiop->uio_resid : 4096;
	buf = kmem_alloc(bufsz, KM_SLEEP);
	s = (struct pcscan *)kmem_alloc(sizeof *s, KM_SLEEP);
	if (eofp)
		*eofp = 0;
	pc_lock(pm);
	for (;;) {
		if (isroot && off < 64) {
			s->name[0] = '.'; s->name[1] = (off ? '.' : 0); s->name[2] = 0;
			ino = ROOTINO;
			next = off + 32;
		} else {
			idx = isroot ? off / 32 - 2 : off / 32;
			i = idx;
			if (error = pc_nextent(dp, &i, s)) {
				if (error == ENOENT) {
					error = 0;
					if (eofp)
						*eofp = 1;
				}
				break;
			}
			next = (isroot ? i + 2 : i) * 32;
			if (s->ent[0] == '.') {
				/* "." or "..": the name as it is, the inode
				 * of the directory it names */
				s->name[0] = '.';
				s->name[1] = (s->ent[1] == '.') ? '.' : 0;
				s->name[2] = 0;
				ino = s->ent[1] == '.' ? DIRINO(entclus(pm, s->ent))
				    : dp->pn_ino;
				if (s->ent[1] == '.' && entclus(pm, s->ent) == pm->pm_rootclus)
					ino = ROOTINO;
			} else if (s->ent[11] & ATTR_DIR)
				ino = DIRINO(entclus(pm, s->ent));
			else
				ino = FILEINO(s->slot);
		}
		len = strlen(s->name);
		if (used + DIRSIZ_(len) > bufsz)
			break;
		d = (struct dirent *)(buf + used);
		d->d_ino = ino;
		d->d_off = next;
		d->d_reclen = DIRSIZ_(len);
		bcopy(s->name, d->d_name, len + 1);
		used += d->d_reclen;
		off = next;
	}
	pc_unlock(pm);
	if (!error && used == 0 && !(eofp && *eofp))
		error = EINVAL;		/* the buffer holds no entry */
	if (!error && used > 0)
		error = uiomove(buf, (long)used, UIO_READ, uiop);
	if (!error)
		uiop->uio_offset = off;
	kmem_free(s, sizeof *s);
	kmem_free(buf, bufsz);
	return error;
}

static int
pc_readlink()
{
	return EINVAL;
}

static int
pc_fsync(vp, cr)
	struct vnode *vp;
	struct cred *cr;
{
	struct pcmnt *pm = VTOPN(vp)->pn_pm;

	if (!pm->pm_ro)
		pc_flush(pm);
	return 0;
}

static void
pc_inactive(vp, cr)
	struct vnode *vp;
	struct cred *cr;
{
	struct pcnode *pn = VTOPN(vp);
	struct pcmnt *pm = pn->pn_pm;

	if (vp->v_count > 0)
		return;
	if (pn == pm->pm_root)
		return;			/* freed by unmount */
	if (pn->pn_flag & PN_GONE) {
		/* removed while it was open: its clusters go now. Nobody
		 * can find the node by its key, so sleeping here is safe */
		pc_lock(pm);
		(void) pc_freechain(pm, pn->pn_clus);
		pc_flush(pm);
		pc_unlock(pm);
	}
	pc_freenode(pn);
}

static int
pc_seek(vp, ooff, noffp)
	struct vnode *vp;
	off_t ooff, *noffp;
{
	return *noffp < 0 ? EINVAL : 0;
}

static int
pc_realvp()
{
	return EINVAL;
}

struct vnodeops pcvnodeops = {
	pc_open,	pc_close,	pc_rd,		pc_wr,
	pc_ioctl,	pc_zero,	pc_getattr,	pc_setattr,
	pc_access,	pc_lookup,	pc_create,	pc_remove,
	pc_nolink,	pc_rename,	pc_mkdir,	pc_rmdir,
	pc_readdir,	pc_nolink,	pc_readlink,	pc_fsync,
	(void (*)())pc_inactive, fs_nosys,	(void (*)())fs_rwlock,
	(void (*)())fs_rwunlock,
	pc_seek,	fs_cmp,		fs_frlock,	pc_space,
	pc_realvp,	fs_nosys,	fs_nosys,	fs_nosys,
	fs_nosys,	fs_nosys,	fs_poll,	fs_nosys,
	fs_pathconf
};
