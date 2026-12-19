/*
 * ktt - the kernel's code runs from TT-RAM.
 *
 * The ASV kernel is loaded at 0x400 and runs where it was loaded, in
 * ST-RAM, which a TT's 68030 reads several times slower than TT-RAM. Every
 * system call, interrupt and page fault is paid at that rate, whatever
 * memory the program that asked lives in.
 *
 * How the kernel sees its own memory: the translation control register is
 * 0x82C07760 - 4 KB pages, three table levels of 7, 7 and 6 bits (32 MB,
 * 256 KB and 4 KB a slot), and a supervisor root pointer of its own. The
 * supervisor's level A table maps all 4 GB onto itself, 32 MB a slot,
 * with early-termination descriptors (0x59 + n * 0x02000000); only the
 * kernel's virtual areas (the u-area at 0x4E000000, kernel memory at
 * 0x46000000) have real tables under them. And in front of the tables
 * the transparent translation register TT0 = 0x003F8143 lets every
 * supervisor access (function codes 4-7) to 0x00000000-0x3FFFFFFF
 * through untranslated, so the tables' slot 0 is never looked at.
 *
 * So: copy the pages that hold the kernel's code into TT-RAM, put a real
 * table under slot 0 of level A that maps those pages' addresses to the
 * copies (and every other page of the first 32 MB onto itself), and
 * narrow TT0 to function code 5, supervisor data. Instruction fetches
 * (function code 6) then go through the tables and find the copies;
 * every data access still goes straight to where it always went. Nothing
 * is relinked and no address changes.
 *
 * What that means for anything that WRITES kernel code after this module
 * is loaded (a debugger's breakpoint, a patch through /dev/kmem): the
 * write goes to the original, which is no longer what runs. Load this
 * module last; unload it before patching.
 *
 * The tables go all the way down to 4 KB pages for the whole 32 MB:
 * vatopte() wants a three-level answer for an address it is asked about.
 *
 * The idea, and the warning about vatopte(), are Theiman's
 * (atari-forum.com, atari.love/systemv), who did it from user space with
 * a system call added to the running kernel; this is a loadable module
 * instead, and written from his description.
 */
#include <sys/types.h>
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/errno.h>
#include <sys/kmem.h>
#include <sys/cmn_err.h>
#include "sys/moddefs.h"

#define	KTT_PAGE	4096
#define	KTT_FIRST	0x2000UL	/* below: start-up code, and its variables */
#define	KTT_MAXPG	256		/* 1 MB of kernel code */
#define	KTT_TT0		0x003F8143UL	/* what the kernel sets */
#define	KTT_TT0_DATA	0x003F8150UL	/* the same range, function code 5 only */
#define	KTT_SLOT0	0x00000059UL	/* level A, slot 0: the first 32 MB onto itself */
#define	KTT_TTRAM	0x01000000UL	/* TT-RAM starts here */
#define	KTT_PG		0x19		/* a page: used, modified, valid */
#define	KTT_TBL		0x0a		/* a table of 4-byte descriptors, used */
#define	KTT_NB		128		/* level B: 128 slots of 256 KB */
#define	KTT_NC		64		/* level C: 64 pages */
#define	KTT_TBLSZ	(KTT_NB * 4 + KTT_NB * KTT_NC * 4)

extern char _etext[];
extern caddr_t vatopte();

static int ktt_load(), ktt_unload();

MOD_MISC_WRAPPER(ktt, ktt_load, ktt_unload, "kernel code in TT-RAM (ktt)");

static caddr_t ktt_copy_mem, ktt_tbl_mem;	/* as kmem_alloc gave them */
static unsigned long ktt_copy_len, ktt_tbl_len;
static unsigned long ktt_pa[KTT_MAXPG];		/* where each page's copy is */
static unsigned long *ktt_a;			/* the supervisor's level A table */
static int ktt_on;

/*
 * pmove (a0),tt0 / pmove tt0,(a0) / pmove srp,(a0) / pflusha, as words.
 * The compiler does not know the words read or write what a0 points at:
 * volatile keeps the stores before them and the loads after.
 */
static void
ktt_set_tt0(val)
unsigned long val;
{
	volatile unsigned long v = val;
	register volatile unsigned long *p asm("a0") = &v;

	asm volatile (".word 0xf010,0x0800" : : "a" (p));
}

static unsigned long
ktt_get_tt0()
{
	volatile unsigned long v = 0;
	register volatile unsigned long *p asm("a0") = &v;

	asm volatile (".word 0xf010,0x0a00" : : "a" (p));
	return v;
}

static unsigned long *
ktt_get_srp()
{
	volatile unsigned long v[2];
	register volatile unsigned long *p asm("a0") = v;

	v[0] = v[1] = 0;
	asm volatile (".word 0xf010,0x4a00" : : "a" (p));
	return (unsigned long *)v[1];
}

static void
ktt_flush()
{
	asm volatile (".word 0xf000,0x2400");
}

/* the physical address of a page of kernel memory, 0 if it has none */
static unsigned long
ktt_phys(va)
caddr_t va;
{
	unsigned long *pte = (unsigned long *)vatopte(va);

	if (pte == (unsigned long *)-1 || (*pte & 3) != 1)
		return 0;
	return *pte & ~(unsigned long)(KTT_PAGE - 1);
}

static void
ktt_free()
{
	if (ktt_copy_mem)
		kmem_free(ktt_copy_mem, ktt_copy_len);
	if (ktt_tbl_mem)
		kmem_free(ktt_tbl_mem, ktt_tbl_len);
	ktt_copy_mem = ktt_tbl_mem = (caddr_t)0;
}

static int
ktt_load()
{
	unsigned long end = ((unsigned long)_etext + KTT_PAGE - 1) & ~(unsigned long)(KTT_PAGE - 1);
	unsigned long npg = (end - KTT_FIRST) / KTT_PAGE, va, pa, *b, *c, bpa;
	caddr_t copy, tbl;
	int i, j, s;

	if (cputype != 68030 || npg == 0 || npg > KTT_MAXPG)
		return ENXIO;
	ktt_a = ktt_get_srp();
	if (ktt_get_tt0() != KTT_TT0 || ktt_a == (unsigned long *)0 || ktt_a[0] != KTT_SLOT0) {
		cmn_err(CE_CONT, "ktt: not the memory map this was written for (TT0 %x, slot 0 %x); nothing changed\n",
		    ktt_get_tt0(), ktt_a ? ktt_a[0] : 0);
		return ENXIO;
	}
	/* a page more than needed of each, to start on a page */
	ktt_copy_len = (npg + 1) * KTT_PAGE;
	ktt_tbl_len = KTT_TBLSZ + KTT_PAGE;
	ktt_copy_mem = (caddr_t)kmem_alloc(ktt_copy_len, KM_NOSLEEP);
	ktt_tbl_mem = (caddr_t)kmem_zalloc(ktt_tbl_len, KM_NOSLEEP);
	if (ktt_copy_mem == (caddr_t)0 || ktt_tbl_mem == (caddr_t)0) {
		ktt_free();
		return ENOMEM;
	}
	copy = (caddr_t)(((unsigned long)ktt_copy_mem + KTT_PAGE - 1) & ~(unsigned long)(KTT_PAGE - 1));
	tbl = (caddr_t)(((unsigned long)ktt_tbl_mem + KTT_PAGE - 1) & ~(unsigned long)(KTT_PAGE - 1));
	for (i = 0; i < npg; i++) {
		pa = ktt_phys(copy + i * KTT_PAGE);
		if (pa < KTT_TTRAM) {
			/* ST-RAM again (no TT-RAM, or the kernel hands out
			 * ST-RAM first): nothing to gain */
			cmn_err(CE_CONT, "ktt: no TT-RAM for the kernel's code (page %d is at %x); nothing changed\n", i, pa);
			ktt_free();
			return ENOMEM;
		}
		ktt_pa[i] = pa;
	}
	/*
	 * Level B in the first 512 bytes, then the 128 level C tables of
	 * 256 bytes: none crosses a page, and each page's own address is
	 * asked for, so the pages need not be next to each other.
	 */
	b = (unsigned long *)tbl;
	if ((bpa = ktt_phys(tbl)) == 0) {
		ktt_free();
		return ENOMEM;
	}
	for (i = 0; i < KTT_NB; i++) {
		c = (unsigned long *)(tbl + KTT_NB * 4 + i * KTT_NC * 4);
		pa = ktt_phys((caddr_t)((unsigned long)c & ~(unsigned long)(KTT_PAGE - 1)));
		if (pa == 0) {
			ktt_free();
			return ENOMEM;
		}
		b[i] = (pa + ((unsigned long)c & (KTT_PAGE - 1))) | KTT_TBL;
		for (j = 0; j < KTT_NC; j++) {
			va = ((unsigned long)i << 18) | ((unsigned long)j << 12);
			if (va >= KTT_FIRST && va < end)
				c[j] = ktt_pa[(va - KTT_FIRST) / KTT_PAGE] | KTT_PG;
			else
				c[j] = va | KTT_PG;
		}
	}
	/* the code does not change while it is copied; checked all the same
	 * (not with interrupts off: that is most of a megabyte of ST-RAM) */
	bcopy((caddr_t)KTT_FIRST, copy, npg * KTT_PAGE);
	if (bcmp((caddr_t)KTT_FIRST, copy, npg * KTT_PAGE) != 0) {
		cmn_err(CE_CONT, "ktt: the kernel's code changed while it was copied; nothing changed\n");
		ktt_free();
		return EAGAIN;
	}
	s = splhi();
	ktt_a[0] = (bpa + ((unsigned long)b & (KTT_PAGE - 1))) | KTT_TBL;
	ktt_set_tt0(KTT_TT0_DATA);
	ktt_flush();
	ktt_on = 1;
	splx(s);
	cmn_err(CE_CONT, "ktt: kernel code %x-%x runs from TT-RAM (%d pages, first at %x)\n",
	    KTT_FIRST, end - 1, npg, ktt_pa[0]);
	return 0;
}

static int
ktt_unload()
{
	int s;

	if (ktt_on) {
		s = splhi();
		ktt_set_tt0(KTT_TT0);
		ktt_a[0] = KTT_SLOT0;
		ktt_flush();
		ktt_on = 0;
		splx(s);
	}
	ktt_free();
	return 0;
}
