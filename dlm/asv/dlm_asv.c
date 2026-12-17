/*
 * dlm_asv.c -- Atari System V glue for the loadable-module core
 * (../upstream, Ash Nazag's DLM, built with -DDLM_ASV and asv.patch).
 *
 * dlminit()	the loader's start: the kernel configuration calls it from
 *		io_init (master.d "ox dlm"), before the first process.
 * spare rows	cunix sizes cdevsw to the drivers configured, and a
 *		character major reaches its row through MAJOR[] (external
 *		to internal; unused entries hold cdevcnt).  The placeholder
 *		drivers dlma .. dlmh (external majors DLM_SPARE_EXT ..)
 *		give rows with no entries; a module's major registered
 *		with modadm is pointed at one of them.
 * stext	the start of the kernel's text, which ASV's kernel has no
 *		symbol for: 0x400 (bootargs, then start at 0x440).
 * dlmstart()	ST-RAM set aside at boot for the modules' DMA (the snd
 *		module's ring, the acsi module's buffer):
 *		dlm_stram_take(), dlm_stram_give().
 * stubs	the exec-format, STREAMS-module and filesystem linkages
 *		replace stock tables and are not built for ASV yet.
 *
 * K&R C, built with the AMIX/ASV kernel flags (-traditional).
 */

#include "sys/types.h"
#include "sys/param.h"
#include "sys/sysmacros.h"
#include "sys/conf.h"
#include "sys/stream.h"
#include "dlm.h"

#define	DLM_SPARE_EXT	110	/* the placeholders' external majors */
#define	DLM_NSPARE	8

__asm__(".globl stext\n\t.set stext,0x400");

extern char	MINOR[];
extern int	dlm_cempty();

static int	spare_row[DLM_NSPARE];	/* internal row, -1 = none */
static int	spare_ext[DLM_NSPARE];	/* external major on it, -1 = free */
int		dlm_nspare;

/*
 * The offsets upstream reads module data and switch rows by, against
 * ASV's own structures: a mismatch fails the compile here.
 */
#define	CHECK(n, c)	static char n[(c) ? 1 : -1]
#define	OFF(t, f)	((int)&((t *)0)->f)
CHECK(ck_cdsz, sizeof (struct cdevsw) == 60);
CHECK(ck_cdxhalt, OFF(struct cdevsw, d_xhalt) == 36);
CHECK(ck_cddrv, OFF(struct cdevsw, d_driver) == 40);
CHECK(ck_cdttys, OFF(struct cdevsw, d_ttys) == 48);
CHECK(ck_cdstr, OFF(struct cdevsw, d_str) == 52);
CHECK(ck_cdflag, OFF(struct cdevsw, d_flag) == 56);
CHECK(ck_drvsz, sizeof (struct mod_drv_data) == 108);
CHECK(ck_drvbc, OFF(struct mod_drv_data, drv_bcount) == 36);
CHECK(ck_drvcd, OFF(struct mod_drv_data, drv_cdevsw) == 40);
CHECK(ck_drvcm, OFF(struct mod_drv_data, drv_cmajor) == 100);
CHECK(ck_drvcc, OFF(struct mod_drv_data, drv_ccount) == 104);
CHECK(ck_qisz, sizeof (struct qinit) == 28);
CHECK(ck_qiopen, OFF(struct qinit, qi_qopen) == 8);
CHECK(ck_qiclose, OFF(struct qinit, qi_qclose) == 12);
CHECK(ck_qiminfo, OFF(struct qinit, qi_minfo) == 20);
CHECK(ck_qimstat, OFF(struct qinit, qi_mstat) == 24);
CHECK(ck_stsz, sizeof (struct streamtab) == 16);

#define	ROW(e)	((int)(unsigned char)MAJOR[e])

/*
 * At boot ASV moves the entries of every old-style row (d_flag =
 * &nodevflag, D_OLD: what cunix gives a driver without entry points, the
 * placeholders too) into shadowcsw and fills the row with its gateway,
 * gen_copen .. gen_ioctl.  A placeholder's row is recognised by its
 * shadow (nulldev open and close, nodev for the rest) and put back to
 * the plain empty form, which upstream's tests and linkages expect.
 */
extern struct cdevsw shadowcsw[];
extern int	nodevflag;
extern int	nodev(), nulldev();

static int
asv_placeholder(r)
	int r;
{
	struct cdevsw *cp = &cdevsw[r], *sp = &shadowcsw[r];

	if (cp->d_flag != &nodevflag)
		return dlm_cempty(cp);
	if (sp->d_open != nulldev || sp->d_close != nulldev ||
	    sp->d_read != nodev || sp->d_write != nodev ||
	    sp->d_ioctl != nodev || cp->d_ttys != 0 || cp->d_str != 0)
		return 0;
	cp->d_open = cp->d_close = nulldev;
	cp->d_read = cp->d_write = cp->d_ioctl = cp->d_mmap = nodev;
	cp->d_segmap = cp->d_poll = cp->d_xpoll = cp->d_xhalt = nodev;
	cp->d_driver = cp->d_devmap = 0;
	return dlm_cempty(cp);
}

void
dlminit()
{
	int i, e, r;

	for (i = 0; i < DLM_NSPARE; i++) {
		spare_row[i] = spare_ext[i] = -1;
		e = DLM_SPARE_EXT + i;
		r = ROW(e);
		if (r < cdevcnt && asv_placeholder(r)) {
			spare_row[i] = r;
			MAJOR[e] = cdevcnt;	/* the placeholder's own major: none */
			dlm_nspare++;
		}
	}
	dlm_init();
	if (dlm_inited)
		printf("dlm: %d spare driver rows\n", dlm_nspare);
}

/*
 * The row for external major ext: the one it was given, or with take a
 * free spare row, which MAJOR[ext] then points at.  Negative errno: a
 * static driver has the major (EEXIST), no spare row is left (ECONFIG).
 */
int
dlm_asv_row(ext, take)
	int ext, take;
{
	int i;

	if (ext < 0 || ext >= DLM_SPARE_EXT)
		return -EINVAL;
	for (i = 0; i < DLM_NSPARE; i++)
		if (spare_ext[i] == ext)
			return spare_row[i];
	if (!take)
		return -ENXIO;
	if (ROW(ext) < cdevcnt)
		return -EEXIST;
	for (i = 0; i < DLM_NSPARE; i++)
		if (spare_row[i] >= 0 && spare_ext[i] < 0) {
			spare_ext[i] = ext;
			MINOR[ext] = 0;
			MAJOR[ext] = spare_row[i];
			return spare_row[i];
		}
	return -ECONFIG;
}

/* a registration that failed: the row is free again */
void
dlm_asv_unrow(row)
	int row;
{
	int i;

	for (i = 0; i < DLM_NSPARE; i++)
		if (spare_row[i] == row && spare_ext[i] >= 0) {
			MAJOR[spare_ext[i]] = cdevcnt;
			spare_ext[i] = -1;
		}
}

/* the external major a row serves, for modstat */
int
dlm_asv_ext(row)
	int row;
{
	int i;

	for (i = 0; i < DLM_NSPARE; i++)
		if (spare_row[i] == row && spare_ext[i] >= 0)
			return spare_ext[i];
	return row;
}

/* ---- linkages not built for ASV yet (dlm_fs.c) ---- */

void
dlm_fs_init()
{
}

int
dlm_fsbusy(m)
	struct dlm_mod *m;
{
	return 0;
}

static int
nofs()
{
	return EINVAL;
}

static void
nofsinfo()
{
}

struct mod_operations mod_fsops = { nofs, nofs, nofsinfo };

/*
 * dlmstart() (io_start: after memory is set up, before the first
 * process): ST-RAM set aside for the modules' DMA, taken while ST-RAM is
 * still free, as the static drivers take theirs; later the kernel has
 * none to give (the snd module loaded from rc2 got TT-RAM, 0x106C000,
 * which the sound DMA cannot reach).  Two areas: 64 KB, the snd module's
 * ring, and 16 KB, the acsi module's transfer buffer (the ST DMA chip
 * reaches ST-RAM only).  A module takes the smallest free area that
 * holds what it asks for with dlm_stram_take() and gives it back with
 * dlm_stram_give().
 */
#define	DLM_NSTRAM	2
#define	DLM_ST_RAM	0x40000000	/* iomem_alloc's attribute: ST-RAM */
#define	DLM_ST_TOP	0x400000	/* where the ST DMA's reach ends */

extern caddr_t	iomem_alloc();
extern void	iomem_free();
extern paddr_t	kvtophys();

static struct {
	int	size;
	caddr_t	mem;
	int	out;
} dlm_stram[DLM_NSTRAM] = { { 0x4000 }, { 0x10000 } };	/* smallest first */

void
dlmstart()
{
	int i, kb = 0;

	for (i = 0; i < DLM_NSTRAM; i++) {
		caddr_t m = iomem_alloc(dlm_stram[i].size, DLM_ST_RAM);

		if (m != 0 && (unsigned long)kvtophys(m) + dlm_stram[i].size > DLM_ST_TOP) {
			iomem_free(m, dlm_stram[i].size);
			m = 0;
		}
		dlm_stram[i].mem = m;
		if (m != 0)
			kb += dlm_stram[i].size / 1024;
	}
	if (kb != 0)
		printf("dlm: %d KB of ST-RAM set aside for DMA\n", kb);
}

caddr_t
dlm_stram_take(size)
	int size;
{
	int i;

	for (i = 0; i < DLM_NSTRAM; i++)
		if (dlm_stram[i].mem != 0 && !dlm_stram[i].out && size <= dlm_stram[i].size) {
			dlm_stram[i].out = 1;
			return dlm_stram[i].mem;
		}
	return 0;
}

void
dlm_stram_give(p)
	caddr_t p;
{
	int i;

	for (i = 0; i < DLM_NSTRAM; i++)
		if (p != 0 && p == dlm_stram[i].mem)
			dlm_stram[i].out = 0;
}
