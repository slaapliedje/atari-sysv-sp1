/*
 * fsck.c - fsck for pcfs: checks, and with -y repairs, a FAT12/16/32
 * volume the way the pcfs driver reads it (sp1/driver-pcfs), so the TOS
 * side of a disk, or a USB stick, can be put right from Unix.
 *
 *	fsck -F pcfs [-n | -y] [-o part=N] special
 *	/usr/lib/fs/pcfs/fsck [-n | -y | -m] [-o part=N] special
 *
 *	-n	look only, change nothing (the default)
 *	-y	repair everything found
 *	-m	only say whether the volume was cleanly unmounted (exit 0 if so)
 *	-o part=N  the Nth FAT partition on a whole disk, from 1
 *
 * The special is a whole disk (slice f, /dev/dsk/usbN) or a single FAT
 * volume; the partition is found as pcfs finds it: an Atari (AHDI) root
 * sector with its XGM chain, else a PC (MBR) table, else a bare volume.
 * GEMDOS (GEM, BGM) partitions are FAT16 whatever their size, with
 * logical sectors that may be larger than 512 bytes.
 *
 * What it checks: the FAT copies agree; every chain from a directory
 * entry runs through valid clusters to its end; no cluster is in two
 * chains (cross-linked) or in none (lost); a file's chain is as long as
 * its size needs; a directory's "." and ".." point where they should;
 * the cleanly-unmounted mark (FAT16/32); FAT32's free-cluster count.
 * What -y does: a chain that runs into a free, bad or impossible entry
 * ends there; of two chains sharing clusters the second is cut where
 * they meet; a chain longer than its file needs is cut and the rest
 * freed; a file larger than its chain is shortened to it; a directory
 * with no valid first cluster is removed from its parent; lost clusters
 * are freed; the FAT copies are made the same as the first; the mark is
 * set clean and the free count put right.  Nothing is changed on a
 * mounted volume.
 *
 * On ASV a program cannot seek a raw disk past 2 GB, so a volume (or the
 * part of it in use) beyond that cannot be checked through /dev/rdsk;
 * USB sticks are read through the ub driver instead (/dev/ub0's
 * UBIOC_RD and UBIOC_WR), which has no such limit.
 *
 * Exit: 0 clean, 1 errors found and repaired, 4 errors left (-n), 8 could
 * not check, 32 (with -m) not cleanly unmounted, 33 mounted.
 *
 * Builds on the PC too (cc -o fsck fsck.c), for image files.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/stat.h>
#ifdef ASV
#include "../driver-ub/ubioc.h"
extern int ioctl(int, int, ...);
#define MAXBLK	(0x7FFFFFFFUL / 512)	/* lseek's limit: 2 GB */
#endif

#define ulong fs_ulong
typedef unsigned long ulong;
typedef unsigned char uchar;

#define EX_OK		0
#define EX_FIXED	1
#define EX_LEFT		4
#define EX_FAIL		8
#define EX_DIRTY	32
#define EX_MOUNTED	33

static int	fd = -1, ubfd = -1, ubunit = -1, writing, fixing, errors, fixed;
static const char *special;

/* ---- the disk: 512-byte blocks from the start of the device ---- */

static int dio(ulong blk, ulong n, char *buf, int wr)
{
#ifdef ASV
	if (ubunit >= 0) {
		struct ub_rw rw;
		ulong k;

		while (n) {
			k = n > UB_RWMAX / 512 ? UB_RWMAX / 512 : n;
			rw.unit = ubunit;
			rw.lba = blk;
			rw.n = k;
			rw.buf = buf;
			if (ioctl(ubfd, wr ? UBIOC_WR : UBIOC_RD, &rw) < 0)
				return -1;
			blk += k; n -= k; buf += k * 512;
		}
		return 0;
	}
	if (blk + n > MAXBLK) {
		fprintf(stderr, "fsck: block %lu is past 2 GB, where ASV cannot seek a raw disk\n", blk);
		return -1;
	}
#endif
	if (lseek(fd, (off_t)blk * 512, SEEK_SET) == (off_t)-1)
		return -1;
	if (wr)
		return write(fd, buf, n * 512) == (int)(n * 512) ? 0 : -1;
	return read(fd, buf, n * 512) == (int)(n * 512) ? 0 : -1;
}

/* the end of a problem's line: what -y did, or that -n left it */
static void did(const char *what)
{
	if (fixing && *what)
		printf(": %s\n", what);
	else if (!fixing)
		printf(" (left as it is)\n");
}

static void die(const char *what)
{
	fprintf(stderr, "fsck: %s: %s\n", special, what);
	exit(EX_FAIL);
}

static void rd(ulong blk, ulong n, void *buf)
{
	if (dio(blk, n, (char *)buf, 0) < 0) {
		fprintf(stderr, "fsck: %s: cannot read block %lu: %s\n", special, blk, strerror(errno));
		exit(EX_FAIL);
	}
}

static void wr(ulong blk, ulong n, void *buf)
{
	if (!writing)
		return;
	if (dio(blk, n, (char *)buf, 1) < 0) {
		fprintf(stderr, "fsck: %s: cannot write block %lu: %s\n", special, blk, strerror(errno));
		exit(EX_FAIL);
	}
}

static ulong le16(const uchar *p) { return p[0] | (ulong)p[1] << 8; }
static ulong le32(const uchar *p) { return le16(p) | le16(p + 2) << 16; }
static ulong be32(const uchar *p) { return (ulong)p[0] << 24 | (ulong)p[1] << 16 | p[2] << 8 | p[3]; }
static void put16(uchar *p, ulong v) { p[0] = v; p[1] = v >> 8; }
static void put32(uchar *p, ulong v) { put16(p, v); put16(p + 2, v >> 16); }

static void *xalloc(ulong n)
{
	void *p = malloc(n ? n : 1);

	if (p == NULL)
		die("out of memory");
	memset(p, 0, n ? n : 1);
	return p;
}

/* ---- the partition, as pcfs finds it ---- */

static int isfatboot(const uchar *b)
{
	ulong bps = le16(b + 11), spc = b[13];

	if (bps < 512 || bps > 32768 || (bps & (bps - 1)))
		return 0;
	if (spc == 0 || (spc & (spc - 1)))
		return 0;
	return le16(b + 14) != 0 && b[16] != 0 && b[16] <= 2;
}

static int ahdi_gem(const uchar *id)
{
	return (id[0] == 'G' && id[1] == 'E' && id[2] == 'M') ||
	    (id[0] == 'B' && id[1] == 'G' && id[2] == 'M') ||
	    (id[0] == 'F' && id[1] == '3' && id[2] == '2');
}

static int findpart(int n, ulong *startp, int *gemp)
{
	uchar b[512], x[512];
	const uchar *e;
	ulong xstart, xs, nx;
	int i, guard;

	rd(0, 1, b);
	if (isfatboot(b) && !((b[0x1C6] & 1) && ahdi_gem(b + 0x1C7))) {
		*startp = 0; *gemp = 0;
		return n == 1;
	}
	for (i = 0; i < 4; i++) {
		e = b + 0x1C6 + i * 12;
		if (!(e[0] & 1))
			continue;
		if (ahdi_gem(e + 1)) {
			if (--n == 0) {
				*startp = be32(e + 4); *gemp = e[1] != 'F';
				return 1;
			}
		} else if (e[1] == 'X' && e[2] == 'G' && e[3] == 'M') {
			xstart = xs = be32(e + 4);
			for (guard = 0; guard < 64; guard++) {
				rd(xs, 1, x);
				if ((x[0x1C6] & 1) && ahdi_gem(x + 0x1C7) && --n == 0) {
					*startp = xs + be32(x + 0x1C6 + 4);
					*gemp = x[0x1C7] != 'F';
					return 1;
				}
				if (!(x[0x1C6 + 12] & 1) || x[0x1C7 + 12] != 'X')
					break;
				nx = xstart + be32(x + 0x1C6 + 12 + 4);
				if (nx == xs)
					break;
				xs = nx;
			}
		}
	}
	if (b[510] == 0x55 && b[511] == 0xAA)
		for (i = 0; i < 4; i++) {
			e = b + 0x1BE + i * 16;
			switch (e[4]) {
			case 0x01: case 0x04: case 0x06: case 0x0B: case 0x0C: case 0x0E:
				if (--n == 0) {
					*startp = le32(e + 8); *gemp = 0;
					return 1;
				}
			}
		}
	return 0;
}

/* ---- the volume ---- */

static ulong	pstart;		/* partition start, 512-byte blocks */
static ulong	bps, clsize, clblks, fatblk, fatblks, rootblk, rootents, datablk;
static ulong	nclust, rootclus, fsinfo, fatsecs, totsecs;
static int	fattype, nfats, gem;
static ulong	*fat;		/* every entry, as on disk (FAT32's top bits kept) */
static uchar	*fatdirty;	/* 512-byte blocks of the FAT changed here */
static uchar	*used;		/* clusters some chain from a directory holds */

static void vrd(ulong blk, ulong n, void *buf) { rd(pstart + blk, n, buf); }
static void vwr(ulong blk, ulong n, void *buf) { wr(pstart + blk, n, buf); }

static void readbpb(void)
{
	uchar b[512];
	ulong spc, res, total, fatsz, rootsecs, datasecs, sh, maxent, fl, fsi;

	vrd(0, 1, b);
	if (!isfatboot(b))
		die("no FAT boot sector where the volume starts");
	bps = le16(b + 11); spc = b[13]; res = le16(b + 14); nfats = b[16];
	rootents = le16(b + 17);
	total = le16(b + 19);
	if (total == 0)
		total = le32(b + 32);
	fatsz = le16(b + 22);
	if (fatsz == 0)
		fatsz = le32(b + 36);
	if (total == 0 || fatsz == 0)
		die("the boot sector gives no size");
	rootsecs = (rootents * 32 + bps - 1) / bps;
	if (res + nfats * fatsz + rootsecs >= total)
		die("the boot sector's FAT and root directory fill the volume");
	sh = bps / 512;
	datasecs = total - res - nfats * fatsz - rootsecs;
	totsecs = total;
	fatsecs = fatsz;
	clsize = bps * spc;
	clblks = spc * sh;
	fatblk = res * sh;
	fatblks = fatsz * sh;
	rootblk = (res + nfats * fatsz) * sh;
	datablk = rootblk + rootsecs * sh;
	nclust = datasecs / spc;
	if (rootents == 0 && le16(b + 22) == 0) {
		fattype = 32;
		rootclus = le32(b + 44);
		fl = le16(b + 40);
		if ((fl & 0x80) && (int)(fl & 0x0F) < nfats) {
			fatblk += (fl & 0x0F) * fatblks;
			nfats = 1;
		}
		fsi = le16(b + 48);
		if (fsi != 0 && fsi != 0xFFFF && fsi < res) {
			vrd(fsi * sh, 1, b);
			if (le32(b) == 0x41615252 && le32(b + 484) == 0x61417272)
				fsinfo = fsi * sh;
		}
	} else if (gem || nclust >= 4085)
		fattype = 16;
	else
		fattype = 12;
	maxent = fattype == 32 ? fatsz * (bps / 4) :
	    fattype == 16 ? fatsz * (bps / 2) : fatsz * bps * 2 / 3;
	if (nclust + 2 > maxent)
		nclust = maxent - 2;
}

/* an entry's meaning, whatever the FAT's width */
static ulong val(ulong c) { return fattype == 32 ? fat[c] & 0x0FFFFFFF : fat[c]; }
static ulong badval(void) { return fattype == 12 ? 0xFF7 : fattype == 16 ? 0xFFF7 : 0x0FFFFFF7; }
static ulong eocval(void) { return fattype == 12 ? 0xFFF : fattype == 16 ? 0xFFFF : 0x0FFFFFFF; }
static int iseoc(ulong v) { return v > badval(); }
static int isbad(ulong v) { return v == badval(); }
static int isnext(ulong v) { return v >= 2 && v <= nclust + 1; }

static void setfat(ulong c, ulong v)
{
	ulong off;

	if (fattype == 32)
		v = (fat[c] & 0xF0000000) | (v & 0x0FFFFFFF);
	if (fat[c] == v)
		return;
	fat[c] = v;
	off = fattype == 32 ? c * 4 : fattype == 16 ? c * 2 : c * 3 / 2;
	fatdirty[off / 512] = 1;
	if (fattype == 12 && off % 512 == 511)
		fatdirty[off / 512 + 1] = 1;
}

static void loadfat(void)
{
	ulong n = nclust + 2, i, k, blk, chunk = 64, off;
	uchar *raw, *cmp;
	int copy, differ = 0;

	fat = (ulong *)xalloc(n * sizeof(ulong));
	fatdirty = (uchar *)xalloc(fatblks + 1);
	used = (uchar *)xalloc(n);
	raw = (uchar *)xalloc(chunk * 512 + 2);
	cmp = (uchar *)xalloc(chunk * 512);
	if (fattype == 12) {
		uchar *all = (uchar *)xalloc(fatblks * 512);

		vrd(fatblk, fatblks, all);
		for (i = 0; i < n; i++) {
			off = i * 3 / 2;
			fat[i] = i & 1 ? le16(all + off) >> 4 : le16(all + off) & 0xFFF;
		}
		free(all);
	} else {
		for (blk = 0; blk < fatblks; blk += chunk) {
			k = fatblks - blk < chunk ? fatblks - blk : chunk;
			vrd(fatblk + blk, k, raw);
			for (off = 0; off < k * 512; off += fattype / 8) {
				i = (blk * 512 + off) / (fattype / 8);
				if (i < n)
					fat[i] = fattype == 16 ? le16(raw + off) : le32(raw + off);
			}
		}
	}
	/* the other copies */
	for (copy = 1; copy < nfats; copy++)
		for (blk = 0; blk < fatblks; blk += chunk) {
			k = fatblks - blk < chunk ? fatblks - blk : chunk;
			vrd(fatblk + blk, k, raw);
			vrd(fatblk + copy * fatblks + blk, k, cmp);
			for (i = 0; i < k; i++)
				if (memcmp(raw + i * 512, cmp + i * 512, 512)) {
					fatdirty[blk + i] = 1;
					differ++;
				}
		}
	if (differ) {
		printf("FAT copies differ in %d block%s", differ, differ == 1 ? "" : "s"); did("the first copy is used");
		errors++;
		fixed++;
	}
	free(raw);
	free(cmp);
}

static void writefat(void)
{
	ulong blk, i, c, first, last, off;
	uchar b[512];
	int copy;

	for (blk = 0; blk < fatblks; blk++) {
		if (!fatdirty[blk])
			continue;
		if (fattype == 12) {
			vrd(fatblk + blk, 1, b);
			first = blk * 512 * 2 / 3;
			last = ((blk + 1) * 512 * 2 + 2) / 3;
			for (c = first ? first - 1 : 0; c <= last && c < nclust + 2; c++) {
				off = c * 3 / 2;
				for (i = 0; i < 2; i++) {
					long at = (long)(off + i) - (long)(blk * 512);
					ulong v;

					if (at < 0 || at >= 512)
						continue;
					v = c & 1 ? fat[c] << 4 : fat[c];
					if (c & 1)
						b[at] = i == 0 ? (b[at] & 0x0F) | (v & 0xF0) : v >> 8;
					else
						b[at] = i == 0 ? v : (b[at] & 0xF0) | ((v >> 8) & 0x0F);
				}
			}
		} else {
			for (i = 0; i < 512; i += fattype / 8) {
				c = (blk * 512 + i) / (fattype / 8);
				if (c >= nclust + 2) {
					/* past the last cluster: as it was */
					uchar o[512];

					vrd(fatblk + blk, 1, o);
					memcpy(b + i, o + i, 512 - i);
					break;
				}
				if (fattype == 16)
					put16(b + i, fat[c]);
				else
					put32(b + i, fat[c]);
			}
		}
		for (copy = 0; copy < nfats; copy++)
			vwr(fatblk + copy * fatblks + blk, 1, b);
	}
}

/* ---- the directories ---- */

static ulong entclus(const uchar *e)
{
	return le16(e + 26) | (fattype == 32 ? le16(e + 20) << 16 : 0);
}

static void setentclus(uchar *e, ulong c)
{
	put16(e + 26, c);
	if (fattype == 32)
		put16(e + 20, c >> 16);
}

static void name83(const uchar *e, char *out)
{
	int i, n = 0;

	for (i = 0; i < 8 && e[i] != ' '; i++)
		out[n++] = i == 0 && e[0] == 0x05 ? (char)0xE5 : e[i];
	if (e[8] != ' ') {
		out[n++] = '.';
		for (i = 8; i < 11 && e[i] != ' '; i++)
			out[n++] = e[i];
	}
	out[n] = '\0';
}

/* claim the chain from first for an entry; returns its length, having
 * ended it where it went wrong (a free, bad or impossible entry, or a
 * cluster another chain holds: *crossp) */
static ulong claim(ulong first, const char *path, int *crossp, ulong max, ulong size)
{
	ulong c = first, prev = 0, n = 0, v;

	*crossp = 0;
	for (;;) {
		if (used[c]) {
			printf("%s: cross-linked with another file at cluster %lu", path, c); did("cut there");
			errors++; fixed++;
			*crossp = 1;
			if (prev)
				setfat(prev, eocval());
			return n;
		}
		used[c] = 1;
		n++;
		v = val(c);
		if (iseoc(v))
			return n;
		if (n == max) {
			/* the file's size is reached: the rest of the chain is not
			 * its own (another file's, or lost: found later) */
			printf("%s: its chain goes on past its %lu bytes", path, size);
			did("ended at the file's end");
			errors++; fixed++;
			setfat(c, eocval());
			return n;
		}
		if (!isnext(v)) {
			printf("%s: its chain runs into %s entry %lu at cluster %lu", path,
			       v == 0 ? "a free" : isbad(v) ? "a bad-cluster" : "an impossible", v, c); did("ended there");
			errors++; fixed++;
			setfat(c, eocval());
			return n;
		}
		prev = c;
		c = v;
	}
}

struct dirq {
	ulong		clus;		/* 0: the FAT12/16 root */
	ulong		parent;		/* its ".." should say this (0 for the root) */
	char		*path;
	struct dirq	*next;
};
static struct dirq *qhead, *qtail;

static void enqueue(ulong clus, ulong parent, const char *path)
{
	struct dirq *q = (struct dirq *)xalloc(sizeof *q);

	q->clus = clus;
	q->parent = parent;
	q->path = (char *)xalloc(strlen(path) + 1);
	strcpy(q->path, path);
	if (qtail)
		qtail->next = q;
	else
		qhead = q;
	qtail = q;
}

static ulong nfiles, ndirs;

/* the entries of one directory block (blocks of 512 bytes, 16 entries);
 * returns 1 at the end of the directory (an entry starting with 0) */
static int dirblock(uchar *b, const struct dirq *d, int *changed, int isroot)
{
	int i, cross;
	uchar *e;
	char nm[16], path[512];
	ulong c, size, n, need;

	for (i = 0; i < 16; i++) {
		e = b + i * 32;
		if (e[0] == 0)
			return 1;
		if (e[0] == 0xE5 || e[11] == 0x0F || (e[11] & 0x08 && !(e[11] & 0x10)))
			continue;
		name83(e, nm);
		c = entclus(e);
		if (!strcmp(nm, ".") || !strcmp(nm, "..")) {
			ulong want = nm[1] ? (d->parent == rootclus && fattype == 32 ? 0 : d->parent) : d->clus;

			if (isroot)
				continue;
			if (c != want && !(nm[1] && fattype == 32 && c == rootclus && want == 0)) {
				printf("%s: its \"%s\" says cluster %lu, not %lu", d->path, nm, c, want); did("put right");
				errors++; fixed++;
				setentclus(e, want);
				*changed = 1;
			}
			continue;
		}
		sprintf(path, "%.400s/%s", d->path, nm);
		size = le32(e + 28);
		if (e[11] & 0x10) {
			ndirs++;
			if (!isnext(c) || used[c]) {
				printf("%s: a folder whose first cluster (%lu) is %s", path, c,
				       isnext(c) ? "another file's" : "impossible"); did("removed");
				errors++; fixed++;
				e[0] = 0xE5;
				*changed = 1;
				continue;
			}
			claim(c, path, &cross, 0, 0);
			enqueue(c, d->clus, path);
			continue;
		}
		nfiles++;
		if (c == 0) {
			if (size) {
				printf("%s: %lu bytes but no clusters", path, size); did("made empty");
				errors++; fixed++;
				put32(e + 28, 0);
				*changed = 1;
			}
			continue;
		}
		if (!isnext(c) || used[c]) {
			printf("%s: its first cluster (%lu) is %s", path, c,
			       isnext(c) ? "another file's" : "impossible"); did("made empty");
			errors++; fixed++;
			setentclus(e, 0);
			put32(e + 28, 0);
			*changed = 1;
			continue;
		}
		need = (size + clsize - 1) / clsize;
		if (need == 0) {
			/* an empty file holding clusters: they go to the lost pass */
			printf("%s: empty, but holds clusters", path); did("let go");
			errors++; fixed++;
			setentclus(e, 0);
			*changed = 1;
			continue;
		}
		n = claim(c, path, &cross, need, size);
		if (n < need) {
			printf("%s: %lu bytes but only %lu cluster%s", path, size, n, n == 1 ? "" : "s");
			if (fixing) printf(": shortened to %lu bytes\n", n * clsize); else did("");
			errors++; fixed++;
			put32(e + 28, n * clsize);
			*changed = 1;
		}
	}
	return 0;
}

static void walk(void)
{
	struct dirq *d;
	uchar *buf = (uchar *)xalloc(clblks * 512);
	ulong blk, c, guard;
	int changed, end, i, cross;

	if (fattype == 32) {
		if (!isnext(rootclus))
			die("the root folder's cluster is impossible");
		claim(rootclus, "/", &cross, 0, 0);
		enqueue(rootclus, 0, "");
	} else
		enqueue(0, 0, "");
	while ((d = qhead) != NULL) {
		qhead = d->next;
		if (qhead == NULL)
			qtail = NULL;
		if (d->clus == 0) {
			/* the fixed root of FAT12/16 */
			end = 0;
			for (blk = rootblk; blk < datablk && !end; blk++) {
				changed = 0;
				vrd(blk, 1, buf);
				end = dirblock(buf, d, &changed, 1);
				if (changed)
					vwr(blk, 1, buf);
			}
		} else {
			end = 0;
			for (c = d->clus, guard = 0; isnext(c) && !end && guard++ <= nclust; c = val(c)) {
				blk = datablk + (c - 2) * clblks;
				vrd(blk, clblks, buf);
				changed = 0;
				for (i = 0; i < (int)clblks && !end; i++)
					end = dirblock(buf + i * 512, d, &changed, d->clus == rootclus && fattype == 32);
				if (changed)
					vwr(blk, clblks, buf);
				if (iseoc(val(c)))
					break;
			}
		}
		free(d->path);
		free(d);
	}
	free(buf);
}

/* clusters in use that no chain from a directory reaches */
static void lost(void)
{
	ulong c, nlost = 0, nchains = 0, v;
	uchar *pointed = (uchar *)xalloc(nclust + 2);

	for (c = 2; c < nclust + 2; c++) {
		v = val(c);
		if (!used[c] && v != 0 && !isbad(v) && isnext(v))
			pointed[v] = 1;
	}
	for (c = 2; c < nclust + 2; c++) {
		v = val(c);
		if (used[c] || v == 0 || isbad(v))
			continue;
		nlost++;
		if (!pointed[c])
			nchains++;
		setfat(c, 0);
	}
	if (nlost) {
		printf("%lu lost cluster%s (%lu KB) in %lu chain%s, held by no file", nlost,
		       nlost == 1 ? "" : "s", nlost * (clsize / 512) / 2,
		       nchains ? nchains : 1, nchains == 1 ? "" : "s"); did("freed");
		errors++; fixed++;
	}
	free(pointed);
}

/* the cleanly-unmounted mark in FAT entry 1: 1 clean, 0 not, -1 no mark */
static int mark(void)
{
	ulong v = val(1);

	if (fattype == 12)
		return -1;
	if (fattype == 16)
		return (v & 0x7FFF) == 0x7FFF ? (v & 0x8000) != 0 : -1;
	return (v & 0x07FFFFFF) == 0x07FFFFFF ? (v & 0x08000000) != 0 : -1;
}

static void setclean(void)
{
	if (mark() == 0)
		setfat(1, val(1) | (fattype == 16 ? 0x8000 : 0x08000000));
}

static void fsinfocheck(ulong nfree, ulong firstfree)
{
	uchar b[512];

	if (!fsinfo)
		return;
	vrd(fsinfo, 1, b);
	if (le32(b + 488) != nfree && le32(b + 488) != 0xFFFFFFFF) {
		printf("FAT32 free count says %lu, it is %lu", le32(b + 488), nfree); did("put right");
		put32(b + 488, nfree);
		put32(b + 492, firstfree);
		vwr(fsinfo, 1, b);
		fixed++;
	}
}

/* is the special mounted?  /etc/mnttab names the block device */
static int mounted(const char *dev)
{
	FILE *f = fopen("/etc/mnttab", "r");
	char line[512], spec[256], alt[256];

	if (f == NULL)
		return 0;
	strcpy(alt, dev);
	if (!strncmp(dev, "/dev/rdsk/", 10))
		sprintf(alt, "/dev/dsk/%s", dev + 10);
	while (fgets(line, sizeof line, f) != NULL)
		if (sscanf(line, "%255s", spec) == 1 && (!strcmp(spec, dev) || !strcmp(spec, alt))) {
			fclose(f);
			return 1;
		}
	fclose(f);
	return 0;
}

static void usage(void)
{
	fprintf(stderr, "usage: fsck [-F pcfs] [-n | -y | -m] [-o part=N] special\n");
	exit(EX_FAIL);
}

int main(int argc, char **argv)
{
	int part = 1, mflag = 0, i, m;
	ulong c, nfree = 0, firstfree = 0;
	char dev[256];
	struct stat st;

	for (i = 1; i < argc && argv[i][0] == '-'; i++) {
		if (!strcmp(argv[i], "-n") || !strcmp(argv[i], "-N"))
			fixing = 0;
		else if (!strcmp(argv[i], "-y") || !strcmp(argv[i], "-Y"))
			fixing = 1;
		else if (!strcmp(argv[i], "-m"))
			mflag = 1;
		else if (!strcmp(argv[i], "-F") && i + 1 < argc)
			i++;		/* fsck -F pcfs passes it on */
		else if (!strcmp(argv[i], "-o") && i + 1 < argc) {
			if (sscanf(argv[++i], "part=%d", &part) != 1 || part < 1)
				usage();
		} else
			usage();
	}
	if (i != argc - 1)
		usage();
	special = argv[i];
	strncpy(dev, special, sizeof dev - 20);
	dev[sizeof dev - 20] = '\0';
	/* the raw device, where there is one */
	if (!strncmp(dev, "/dev/dsk/", 9)) {
		char r[300];

		sprintf(r, "/dev/rdsk/%s", dev + 9);
		if (stat(r, &st) == 0)
			strcpy(dev, r);
	}
	if (fixing && mounted(dev)) {
		fprintf(stderr, "fsck: %s is mounted: unmount it first\n", special);
		return EX_MOUNTED;
	}
	writing = fixing;
#ifdef ASV
	if (!strncmp(dev, "/dev/rdsk/usb", 13) || !strncmp(dev, "/dev/dsk/usb", 12)) {
		ubunit = atoi(dev + (dev[5] == 'r' ? 13 : 12));
		if ((ubfd = open("/dev/ub0", O_RDWR)) < 0 && (ubfd = open("/dev/ub0", O_RDONLY)) < 0) {
			fprintf(stderr, "fsck: /dev/ub0: %s\n", strerror(errno));
			return EX_FAIL;
		}
	} else
#endif
	if ((fd = open(dev, fixing ? O_RDWR : O_RDONLY)) < 0) {
		fprintf(stderr, "fsck: %s: %s\n", dev, strerror(errno));
		return EX_FAIL;
	}
	if (!findpart(part, &pstart, &gem)) {
		fprintf(stderr, "fsck: %s: no FAT partition %d\n", special, part);
		return EX_FAIL;
	}
	readbpb();
	if (mflag && fattype == 12)
		return EX_OK;		/* FAT12 has no mark */
	printf("** %s%s: FAT%d%s, %lu clusters of %lu bytes, %d FAT%s%s\n", special,
	       part > 1 || pstart ? "" : "", fattype, gem ? " (GEMDOS)" : "", nclust, clsize,
	       nfats, nfats == 1 ? "" : "s", fixing ? "" : "; looking only (-n)");
	if (pstart)
		printf("   partition %d, from block %lu\n", part, pstart);
	loadfat();
	m = mark();
	if (mflag) {
		if (m == 0) {
			printf("%s: not cleanly unmounted\n", special);
			return EX_DIRTY;
		}
		printf("%s: clean\n", special);
		return EX_OK;
	}
	if (m == 0)
		printf("** not cleanly unmounted\n");
	printf("** checking the folders and their files\n");
	walk();
	printf("** looking for lost clusters\n");
	lost();
	for (c = 2; c < nclust + 2; c++)
		if (val(c) == 0) {
			if (!nfree)
				firstfree = c;
			nfree++;
		}
	if (fixing) {
		setclean();
		writefat();
		fsinfocheck(nfree, firstfree);
		fsync(fd);
	}
	printf("%lu files, %lu folders, %lu KB free of %lu KB\n", nfiles, ndirs,
	       nfree * (clsize / 512) / 2, nclust * (clsize / 512) / 2);
	if (!errors && m != 0) {
		printf("** clean\n");
		return EX_OK;
	}
	if (!fixing) {
		printf("** %d problem%s found%s; fsck -y repairs %s\n", errors + (m == 0), errors + (m == 0) == 1 ? "" : "s",
		       m == 0 ? " (with the unmount mark)" : "", errors + (m == 0) == 1 ? "it" : "them");
		return EX_LEFT;
	}
	printf("** repaired%s\n", m == 0 ? "; marked clean" : "");
	return EX_FIXED;
}
