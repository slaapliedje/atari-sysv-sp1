/*
 * pcfs.c - a read-only FAT12/16/32 filesystem for Atari System V, so
 * the TOS side of a disk can be mounted from Unix:
 *
 *	mount -F pcfs /dev/dsk/c1d0sf /tos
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
 * bytes. Long (VFAT) names are read; 8.3 names are shown in lower case.
 * Lookups ignore case.
 *
 * Read-only: anything that would change the disk returns EROFS. Files
 * cannot be mapped (no getpage), so programs on it cannot be run in
 * place and mmap fails; read(2) works.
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
#include <sys/open.h>
#include <sys/kmem.h>
#include <sys/conf.h>
#include <sys/mount.h>
#include <sys/cmn_err.h>
#include <sys/fstyp.h>
#include <sys/time.h>

#define	PCFS_VERSION	"pcfs 0.1 (read-only)"

/* mount data: mount -o part=N */
struct pcfs_args {
	int	part;		/* FAT partition on the disk, from 1; 0 = 1 */
	long	tzoff;		/* seconds west of GMT: FAT times are local */
};

struct pcnode;

struct pcmnt {
	struct vfs	*pm_vfs;
	struct vnode	*pm_devvp;
	dev_t		pm_dev;
	u_long		pm_pstart;	/* partition start, 512-byte blocks */
	u_long		pm_bps;		/* bytes per logical sector */
	u_long		pm_clsize;	/* bytes per cluster */
	u_long		pm_fatoff;	/* byte offsets in the partition */
	u_long		pm_rootoff;	/* FAT12/16 root directory */
	u_long		pm_rootents;
	u_long		pm_dataoff;	/* cluster 2 */
	u_long		pm_nclust;	/* data clusters (2 .. nclust+1) */
	u_long		pm_rootclus;	/* FAT32 root directory, else 0 */
	int		pm_fat;		/* 12, 16 or 32 */
	long		pm_free;	/* free clusters, -1 not counted yet */
	long		pm_tzoff;	/* added to FAT (local) times */
	int		pm_part;
	struct pcnode	*pm_nodes;	/* every node in use */
	struct pcnode	*pm_root;
};

/* a node: the root (key 0), a directory (key its first cluster) or a file
 * (key the disk offset of its directory entry, | PN_FILEKEY) */
#define	PN_FILEKEY	0x80000000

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
	u_long		pn_lastidx;	/* cluster chain cache: cluster pn_lastcl */
	u_long		pn_lastcl;	/* is number pn_lastidx of the chain */
};

#define	VTOPN(vp)	((struct pcnode *)(vp)->v_data)
#define	ROOTINO		2

#define	ATTR_RO		0x01
#define	ATTR_VOLUME	0x08
#define	ATTR_DIR	0x10
#define	ATTR_LFN	0x0F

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

/* len bytes from byte off of the device (from the partition start when
 * part), through the buffer cache in 512-byte blocks */
static int
pc_rawread(dev, base, off, dst, len)
	dev_t dev;
	u_long base, off;
	caddr_t dst;
	u_long len;
{
	struct buf *bp;
	u_long blk, o, n;
	int error;

	while (len > 0) {
		blk = base + (off >> 9);
		o = off & 511;
		n = 512 - o;
		if (n > len)
			n = len;
		bp = bread(dev, (daddr_t)blk, 512);
		if (bp->b_flags & B_ERROR) {
			error = geterror(bp);
			brelse(bp);
			return error ? error : EIO;
		}
		bcopy(bp->b_un.b_addr + o, dst, n);
		brelse(bp);
		off += n; dst += n; len -= n;
	}
	return 0;
}

#define	pc_read(pm, off, dst, len) \
	pc_rawread((pm)->pm_dev, (pm)->pm_pstart, (u_long)(off), (caddr_t)(dst), (u_long)(len))

/* the FAT entry for cluster c: the next cluster, or >= 0x0FFFFFF8 at the
 * end of a chain (also for a bad or free entry, which ends it too) */
static int
pc_fatent(pm, c, next)
	struct pcmnt *pm;
	u_long c, *next;
{
	u_char b[4];
	u_long v;
	int error;

	if (c < 2 || c >= pm->pm_nclust + 2) {
		*next = 0x0FFFFFFF;
		return 0;
	}
	switch (pm->pm_fat) {
	case 12:
		if (error = pc_read(pm, pm->pm_fatoff + c + c / 2, b, 2))
			return error;
		v = le16(b);
		v = (c & 1) ? v >> 4 : v & 0xFFF;
		if (v >= 0xFF7)
			v = 0x0FFFFFFF;
		break;
	case 16:
		if (error = pc_read(pm, pm->pm_fatoff + c * 2, b, 2))
			return error;
		v = le16(b);
		if (v >= 0xFFF7)
			v = 0x0FFFFFFF;
		break;
	default:
		if (error = pc_read(pm, pm->pm_fatoff + c * 4, b, 4))
			return error;
		v = le32(b) & 0x0FFFFFFF;
		if (v >= 0x0FFFFFF7)
			v = 0x0FFFFFFF;
		break;
	}
	if (v < 2)
		v = 0x0FFFFFFF;
	*next = v;
	return 0;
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
		if (c < 2 || c >= 0x0FFFFFF7 || ++n > pm->pm_nclust) {
			*clp = 0;
			return 0;
		}
		if (error = pc_fatent(pm, c, &c))
			return error;
	}
	if (c < 2 || c >= 0x0FFFFFF7) {
		*clp = 0;
		return 0;
	}
	pn->pn_lastidx = idx; pn->pn_lastcl = c;
	*clp = c;
	return 0;
}

#define	CLOFF(pm, c)	((pm)->pm_dataoff + ((c) - 2) * (pm)->pm_clsize)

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
	u_long bps, spc, res, nfats, rootents, total, fatsz, rootsecs, datasecs;
	int error;

	b = (u_char *)kmem_alloc(512, KM_SLEEP);
	if (error = pc_read(pm, 0, b, 512))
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
	datasecs = total - res - nfats * fatsz - rootsecs;
	pm->pm_bps = bps;
	pm->pm_clsize = bps * spc;
	pm->pm_fatoff = res * bps;
	pm->pm_rootoff = (res + nfats * fatsz) * bps;
	pm->pm_rootents = rootents;
	pm->pm_dataoff = pm->pm_rootoff + rootsecs * bps;
	pm->pm_nclust = datasecs / spc;
	if (rootents == 0 && le16(b + 22) == 0) {
		pm->pm_fat = 32;
		pm->pm_rootclus = le32(b + 44);
	} else if (gem || pm->pm_nclust >= 4085)
		pm->pm_fat = 16;
	else
		pm->pm_fat = 12;
	/* the FAT must hold every cluster */
	if (pm->pm_fat == 16 && (pm->pm_nclust + 2) * 2 > fatsz * bps)
		pm->pm_nclust = fatsz * bps / 2 - 2;
	else if (pm->pm_fat == 12 && (pm->pm_nclust + 2) * 3 / 2 > fatsz * bps)
		pm->pm_nclust = fatsz * bps * 2 / 3 - 2;
	pm->pm_free = -1;
out:
	kmem_free(b, 512);
	return error;
}

/* ---- nodes ---- */

static long
pc_unixtime(date, time)
	u_short date, time;
{
	static short mdays[] = { 0, 31, 59, 90, 120, 151, 181, 212, 243,
	    273, 304, 334 };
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

	for (pn = pm->pm_nodes; pn; pn = pn->pn_next)
		if (pn->pn_key == key) {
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
#define	FILEINO(off)	(0x10 + ((off) >> 5))	/* below DIRINO's range */

/* directory entries: index i of directory pn, its disk offset in *offp;
 * ENOENT past the end */
static int
pc_dirent(pn, i, ent, offp)
	struct pcnode *pn;
	u_long i;
	u_char *ent;
	u_long *offp;
{
	struct pcmnt *pm = pn->pn_pm;
	u_long per = pm->pm_clsize / 32, c, off;
	int error;

	if (pn->pn_clus == 0) {		/* the FAT12/16 root */
		if (i >= pm->pm_rootents)
			return ENOENT;
		off = pm->pm_rootoff + i * 32;
	} else {
		if (error = pc_clusterof(pn, i / per, &c))
			return error;
		if (c == 0)
			return ENOENT;
		off = CLOFF(pm, c) + (i % per) * 32;
	}
	*offp = off;
	return pc_read(pm, off, ent, 32);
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

/* 8.3 name, lower case */
static int
shortname(e, nm)
	u_char *e;
	char *nm;
{
	int i, n = 0;
	u_char c;

	for (i = 0; i < 8 && e[i] != ' '; i++) {
		c = (i == 0 && e[0] == 0x05) ? 0xE5 : e[i];
		nm[n++] = (c >= 'A' && c <= 'Z') ? c + 32 : c;
	}
	if (e[8] != ' ') {
		nm[n++] = '.';
		for (i = 8; i < 11 && e[i] != ' '; i++)
			nm[n++] = (e[i] >= 'A' && e[i] <= 'Z') ? e[i] + 32 : e[i];
	}
	nm[n] = 0;
	return n;
}

/*
 * The next real entry of directory pn at or after index *ip: its name
 * (the long one when present and its checksum matches), the 32-byte 8.3
 * entry and its disk offset. *ip is left past it. ENOENT at the end.
 */
struct pcscan {
	char	name[MAXNAMELEN];
	u_char	ent[32];
	u_long	off;
};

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
	static char where[] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
	int error;

	for (;;) {
		if (error = pc_dirent(pn, *ip, e, &s->off))
			return error;
		(*ip)++;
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
				ch = le16(e + where[j]);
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
		} else
			shortname(e, s->name);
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

/* the directory node for first cluster c (0 or the FAT32 root: the root) */
static int
pc_dirnode(pm, c, pnp)
	struct pcmnt *pm;
	u_long c;
	struct pcnode **pnp;
{
	struct pcnode *pn;
	u_char e[32];
	u_long off;

	if (c == 0 || c == pm->pm_rootclus) {
		VN_HOLD(&pm->pm_root->pn_vnode);
		*pnp = pm->pm_root;
		return 0;
	}
	pn = pc_getnode(pm, c, c, 0, ATTR_DIR, 0, 0, DIRINO(c));
	if (pn->pn_date == 0 && pc_dirent(pn, 0, e, &off) == 0 && e[0] == '.') {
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
	int gem = 0, error;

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
	if (error = VOP_OPEN(&devvp, FREAD, cr)) {
		VN_RELE(devvp);
		return error;
	}
	binval(dev);
	pm = (struct pcmnt *)kmem_zalloc(sizeof *pm, KM_SLEEP);
	pm->pm_vfs = vfsp;
	pm->pm_devvp = devvp;
	pm->pm_dev = dev;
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
	if (error) {
		kmem_free(pm, sizeof *pm);
		(void) VOP_CLOSE(devvp, FREAD, 1, 0, cr);
		VN_RELE(devvp);
		binval(dev);
		return error;
	}
	vfsp->vfs_data = (caddr_t)pm;
	vfsp->vfs_flag |= VFS_RDONLY | VFS_NOTRUNC;
	vfsp->vfs_bsize = pm->pm_clsize;
	vfsp->vfs_dev = dev;
	vfsp->vfs_fstype = pcfstype;
	vfsp->vfs_fsid.val[0] = dev;
	vfsp->vfs_fsid.val[1] = pcfstype | (args.part << 8);
	pm->pm_root = pc_getnode(pm, 0, pm->pm_rootclus, 0, ATTR_DIR, 0, 0, ROOTINO);
	pm->pm_root->pn_vnode.v_flag |= VROOT;
	return 0;
}

static int
pc_unmount(vfsp, cr)
	struct vfs *vfsp;
	struct cred *cr;
{
	struct pcmnt *pm = (struct pcmnt *)vfsp->vfs_data;
	struct pcnode *rp = pm->pm_root;

	if (!suser(cr))
		return EPERM;
	if (pm->pm_nodes != rp || rp->pn_next || rp->pn_vnode.v_count > 1)
		return EBUSY;
	pc_freenode(rp);
	(void) VOP_CLOSE(pm->pm_devvp, FREAD, 1, 0, cr);
	VN_RELE(pm->pm_devvp);
	binval(pm->pm_dev);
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
	u_long c, v;
	long n;
	int error;

	if (pm->pm_free < 0) {
		for (n = 0, c = 2; c < pm->pm_nclust + 2; c++) {
			/* pc_fatent folds free into end-of-chain: read raw */
			u_char b[4];

			switch (pm->pm_fat) {
			case 12:
				if (error = pc_read(pm, pm->pm_fatoff + c + c / 2, b, 2))
					return error;
				v = le16(b);
				v = (c & 1) ? v >> 4 : v & 0xFFF;
				break;
			case 16:
				if (error = pc_read(pm, pm->pm_fatoff + c * 2, b, 2))
					return error;
				v = le16(b);
				break;
			default:
				if (error = pc_read(pm, pm->pm_fatoff + c * 4, b, 4))
					return error;
				v = le32(b) & 0x0FFFFFFF;
			}
			if (v == 0)
				n++;
		}
		pm->pm_free = n;
	}
	bzero((caddr_t)sp, sizeof *sp);
	sp->f_bsize = pm->pm_clsize;
	sp->f_frsize = pm->pm_clsize;
	sp->f_blocks = pm->pm_nclust;
	sp->f_bfree = pm->pm_free;
	sp->f_bavail = pm->pm_free;
	sp->f_files = -1;
	sp->f_ffree = -1;
	sp->f_favail = -1;
	sp->f_fsid = pm->pm_dev;
	strcpy(sp->f_basetype, "pcfs");
	sp->f_flag = ST_RDONLY | ST_NOTRUNC;
	sp->f_namemax = 255;
	sp->f_fstr[0] = 'F'; sp->f_fstr[1] = 'A'; sp->f_fstr[2] = 'T';
	sp->f_fstr[3] = '0' + pm->pm_fat / 10;
	sp->f_fstr[4] = '0' + pm->pm_fat % 10;
	return 0;
}

static int
pc_sync()
{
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
pc_erofs()
{
	return EROFS;
}

static int
pc_zero()
{
	return 0;
}

static int
pc_open(vpp, flag, cr)
	struct vnode **vpp;
	int flag;
	struct cred *cr;
{
	return (flag & FWRITE) ? EROFS : 0;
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
	u_long off, n, c, co, blk, bo;
	struct buf *bp;
	int error = 0;

	if (vp->v_type == VDIR)
		return EISDIR;
	if (uiop->uio_offset < 0)
		return EINVAL;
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
		blk = pm->pm_pstart + ((CLOFF(pm, c) + co) >> 9);
		bo = (CLOFF(pm, c) + co) & 511;
		n = 512 - bo;
		if (n > pm->pm_clsize - co)
			n = pm->pm_clsize - co;
		if (n > pn->pn_size - off)
			n = pn->pn_size - off;
		if (n > uiop->uio_resid)
			n = uiop->uio_resid;
		bp = bread(pm->pm_dev, (daddr_t)blk, 512);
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

	if (t)
		t += pm->pm_tzoff;

	vap->va_type = vp->v_type;
	vap->va_mode = (vp->v_type == VDIR) ? 0555 : 0444;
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

static int
pc_access(vp, mode, flags, cr)
	struct vnode *vp;
	int mode, flags;
	struct cred *cr;
{
	if (mode & VWRITE)
		return EROFS;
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
	u_long i = 0, c;
	int error;

	if (dvp->v_type != VDIR)
		return ENOTDIR;
	if (nm[0] == 0 || nm[0] == '.' && nm[1] == 0) {
		VN_HOLD(dvp);
		*vpp = dvp;
		return 0;
	}
	s = (struct pcscan *)kmem_alloc(sizeof *s, KM_SLEEP);
	if (nm[0] == '.' && nm[1] == '.' && nm[2] == 0) {
		if (dp == pm->pm_root) {
			VN_HOLD(dvp);
			*vpp = dvp;
			error = 0;
		} else if ((error = pc_dirent(dp, 1, s->ent, &s->off)) == 0) {
			error = pc_dirnode(pm, entclus(pm, s->ent), &pn);
			if (!error)
				*vpp = &pn->pn_vnode;
		}
		kmem_free(s, sizeof *s);
		return error;
	}
	while ((error = pc_nextent(dp, &i, s)) == 0) {
		if (s->ent[0] == '.')
			continue;
		if (!nameeq(s->name, nm))
			continue;
		if (s->ent[11] & ATTR_DIR) {
			c = entclus(pm, s->ent);
			if (c == 0) {
				error = ENOENT;
				break;
			}
			pn = pc_getnode(pm, c, c, 0, s->ent[11], le16(s->ent + 24),
			    le16(s->ent + 22), DIRINO(c));
		} else
			pn = pc_getnode(pm, s->off | PN_FILEKEY, entclus(pm, s->ent),
			    le32(s->ent + 28), s->ent[11], le16(s->ent + 24),
			    le16(s->ent + 22), FILEINO(s->off));
		*vpp = &pn->pn_vnode;
		break;
	}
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
				ino = FILEINO(s->off);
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

static void
pc_inactive(vp, cr)
	struct vnode *vp;
	struct cred *cr;
{
	struct pcnode *pn = VTOPN(vp);

	if (vp->v_count > 0)
		return;
	if (pn == pn->pn_pm->pm_root)
		return;			/* freed by unmount */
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
	pc_open,	pc_close,	pc_rd,		pc_erofs,
	pc_ioctl,	pc_zero,	pc_getattr,	pc_erofs,
	pc_access,	pc_lookup,	pc_erofs,	pc_erofs,
	pc_erofs,	pc_erofs,	pc_erofs,	pc_erofs,
	pc_readdir,	pc_erofs,	pc_readlink,	pc_zero,
	(void (*)())pc_inactive, fs_nosys,	(void (*)())fs_rwlock,
	(void (*)())fs_rwunlock,
	pc_seek,	fs_cmp,		fs_frlock,	pc_erofs,
	pc_realvp,	fs_nosys,	fs_nosys,	fs_nosys,
	fs_nosys,	fs_nosys,	fs_poll,	fs_nosys,
	fs_pathconf
};
