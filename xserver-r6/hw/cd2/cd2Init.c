/*
 * cd2Init.c - screen side of Xcd2, the X11R6.3 server for the TKR Crazy
 * Dots II (a Tseng ET4000 VME card) in a TT, under Atari System V (see
 * cd2.h).
 *
 * The card's memory is mapped linear through /dev/mem and cfb draws into
 * it, 8 bits a pixel through the 256-entry palette. The mode is set from
 * scratch, register by register, as XFree86's vgaHW and ET4000 code set
 * it: the card has no BIOS.
 *
 * Tested in LEMU (-M ataritt,vme-video=crazydots2) only. The pixel clocks
 * of a real card are not known here: -clock N picks the ET4000's clock
 * select lines by hand.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <time.h>
#include <utmp.h>

#include "atw.h"
#include "servermd.h"
#include "screenint.h"
#include "colormapst.h"
#include "resource.h"
#include "mi.h"
#include "windowstr.h"
#include "cursorstr.h"
#include "cd2.h"

extern int TellLostMap(), TellGainedMap();
extern Bool cfbScreenInit(), cfbCreateDefColormap();

atwScreenRec	atwScreen;	/* for atwIo.c: vt 0, always on show */

static volatile unsigned char *cd2Reg;	/* ISA I/O */
static volatile unsigned char *cd2Mem;	/* video memory */
static unsigned long cd2MemSize;	/* 1 or 2 MB */
static ColormapPtr cd2InstalledMap;
static int	cd2Dac6;		/* -dac6: 6 bits a primary */
static int	cd2Clock = -1;		/* -clock N, else the mode's */

#define INB(p)		(cd2Reg[p])
#define OUTB(p, v)	(cd2Reg[p] = (unsigned char)(v))

/*
 * Modes. The timings are VESA's where an ET4000 can reach them; 1600x1200
 * is the one LEMU's NetBSD kit runs (an 80 MHz clock gives it 31 Hz, so on
 * a real card it is a mode for an emulator only). clock: the ET4000's
 * clock select lines (0-7) that XFree86's usual et4000 Clocks line
 * "25.175 28.322 31.5 36 40 50 65 80" gives the pixel clock.
 */
static struct cd2Mode {
    int w, h, clock;
    int hss, hse, ht;		/* horizontal sync start, end, total */
    int vss, vse, vt;
    int hneg, vneg;		/* sync polarities */
} cd2Modes[] = {
    {  640,  480, 0,  656,  752,  800,  490,  492,  525, 1, 1 },
    {  800,  600, 4,  840,  968, 1056,  601,  605,  628, 0, 0 },
    { 1024,  768, 6, 1048, 1184, 1344,  771,  777,  806, 1, 1 },
    { 1152,  864, 7, 1184, 1312, 1480,  865,  868,  900, 0, 0 },
    { 1280, 1024, 7, 1328, 1440, 1688, 1025, 1028, 1066, 0, 0 },
    { 1600, 1200, 7, 1632, 1792, 2048, 1201, 1204, 1250, 0, 0 },
};
#define CD2_NMODES (sizeof cd2Modes / sizeof cd2Modes[0])

static struct cd2Mode *cd2Mode;
static atwModeRec cd2AtwMode;		/* width and height, for atwIo.c */
static int	cd2WantW = 1024, cd2WantH = 768;

static PixmapFormatRec formats[] = {
    { 1, 1, BITMAP_SCANLINE_PAD },
    { 8, 8, BITMAP_SCANLINE_PAD },
};
#define NUMFORMATS (sizeof formats / sizeof formats[0])

static int
cd2RdIdx(port, i)
    int port, i;
{
    OUTB(port, i);
    return INB(port + 1);
}

static void
cd2WrIdx(port, i, v)
    int port, i, v;
{
    OUTB(port, i);
    OUTB(port + 1, v);
}

static void
cd2WrAtc(i, v)
    int i, v;
{
    (void)INB(VGA_STAT);	/* the flip-flop to index */
    OUTB(VGA_ATC, i);
    OUTB(VGA_ATC, v);
}

static int
cd2RdAtc(i)
    int i;
{
    (void)INB(VGA_STAT);
    OUTB(VGA_ATC, i);
    return INB(VGA_ATC_R);
}

/*
 * Is it an ET4000? NetBSD's test: ATC 16h bit 4 and CRTC 33h bits 3-0
 * hold what is written (a plain VGA has neither register).
 */
static Bool
cd2IsEt4000()
{
    int old, ok;

    OUTB(ET_KEY1, 0x03);
    OUTB(ET_KEY2, 0xA0);
    old = cd2RdAtc(ET_ATC_MISC);
    cd2WrAtc(ET_ATC_MISC, old ^ 0x10);
    ok = cd2RdAtc(ET_ATC_MISC) == (old ^ 0x10);
    cd2WrAtc(ET_ATC_MISC, old);
    OUTB(VGA_ATC, 0x20);
    if (!ok)
	return FALSE;
    old = cd2RdIdx(VGA_CRTC_I, ET_CR_START);
    cd2WrIdx(VGA_CRTC_I, ET_CR_START, (old & 0xF0) | 0x05);
    ok = (cd2RdIdx(VGA_CRTC_I, ET_CR_START) & 0x0F) == 0x05;
    cd2WrIdx(VGA_CRTC_I, ET_CR_START, old);
    return ok;
}

/* Map the card through /dev/mem and check it is an ET4000. */
static Bool
cd2MapCard()
{
    int fd;
    caddr_t p;

    fd = open("/dev/mem", O_RDWR);
    if (fd < 0) {
	ErrorF("cd2: cannot open /dev/mem (errno %d)\n", errno);
	return FALSE;
    }
    p = mmap((caddr_t)0, CD2_REG_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED,
	     fd, (off_t)CD2_REG_PHYS);
    if (p == (caddr_t)-1) {
	ErrorF("cd2: nothing at %lx (errno %d)\n", CD2_REG_PHYS, errno);
	close(fd);
	return FALSE;
    }
    cd2Reg = (volatile unsigned char *)p;
    OUTB(0x3C3, 0x01);			/* video subsystem on (EmuTOS does the same) */
    OUTB(VGA_MISC_W, INB(VGA_MISC_R) | 0x01);	/* CRTC at 3D4h */
    if (!cd2IsEt4000()) {
	ErrorF("cd2: no ET4000 at %lx\n", CD2_REG_PHYS);
	close(fd);
	return FALSE;
    }
    cd2MemSize = CD2_MEM_MAX;
    p = mmap((caddr_t)0, CD2_MEM_MAX, PROT_READ | PROT_WRITE, MAP_SHARED,
	     fd, (off_t)CD2_MEM_PHYS);
    if (p == (caddr_t)-1) {
	cd2MemSize = CD2_MEM_MAX / 2;
	p = mmap((caddr_t)0, cd2MemSize, PROT_READ | PROT_WRITE, MAP_SHARED,
		 fd, (off_t)CD2_MEM_PHYS);
    }
    close(fd);
    if (p == (caddr_t)-1) {
	ErrorF("cd2: no video memory at %lx (errno %d)\n", CD2_MEM_PHYS, errno);
	return FALSE;
    }
    cd2Mem = (volatile unsigned char *)p;
    return TRUE;
}

/*
 * How much memory answers: with the linear map on, a pattern at 1 MB
 * that does not show at 0 (and reads back) means 2 MB. Call with the
 * mode set (chain 4, the linear map on).
 */
static void
cd2MemProbe()
{
    volatile unsigned long *lo = (volatile unsigned long *)cd2Mem;
    volatile unsigned long *hi;

    if (cd2MemSize < CD2_MEM_MAX)
	return;
    hi = (volatile unsigned long *)(cd2Mem + CD2_MEM_MAX / 2);
    *lo = 0x12345678UL;
    *hi = 0x9ABCDEF0UL;
    if (*hi != 0x9ABCDEF0UL || *lo != 0x12345678UL)
	cd2MemSize = CD2_MEM_MAX / 2;
    *lo = 0;
    *hi = 0;
}

/*
 * The mode, register by register, as XFree86 3.3.6 sets it (vgaHW.c and
 * et4_driver.c ET4000Init for 8 bpp): chain 4, the ATC's 8-bit pixels
 * at the full clock ("fast 256 colour mode"), double-word addressing,
 * the vertical bit 10s in CRTC 35h, then the linear map at VME 0xC00000.
 */
static void
cd2SetMode(m)
    struct cd2Mode *m;
{
    int crtc[25], i, clk, misc;
    int hd = m->w >> 3, hss = m->hss >> 3, hse = m->hse >> 3, ht = m->ht >> 3;
    int vd = m->h, vss = m->vss, vse = m->vse, vt = m->vt;
    int offset = m->w >> 3;	/* 8 bytes a unit with double words */

    clk = cd2Clock >= 0 ? cd2Clock : m->clock;

    crtc[0x00] = (ht - 5) & 0xFF;
    crtc[0x01] = (hd - 1) & 0xFF;
    crtc[0x02] = (hd - 1) & 0xFF;	/* blank from the display end */
    crtc[0x03] = ((ht - 1) & 0x1F) | 0x80;
    crtc[0x04] = hss & 0xFF;
    crtc[0x05] = (((ht - 1) & 0x20) << 2) | (hse & 0x1F);
    crtc[0x06] = (vt - 2) & 0xFF;
    crtc[0x07] = (((vt - 2) & 0x100) >> 8) | (((vd - 1) & 0x100) >> 7) |
		 ((vss & 0x100) >> 6) | (((vd - 1) & 0x100) >> 5) | 0x10 |
		 (((vt - 2) & 0x200) >> 4) | (((vd - 1) & 0x200) >> 3) |
		 ((vss & 0x200) >> 2);
    crtc[0x08] = 0x00;
    crtc[0x09] = (((vd - 1) & 0x200) >> 4) | 0x40;
    crtc[0x0A] = 0x00;
    crtc[0x0B] = 0x00;
    crtc[0x0C] = 0x00;
    crtc[0x0D] = 0x00;
    crtc[0x0E] = 0x00;
    crtc[0x0F] = 0x00;
    crtc[0x10] = vss & 0xFF;
    crtc[0x11] = (vse & 0x0F) | 0x20;
    crtc[0x12] = (vd - 1) & 0xFF;
    crtc[0x13] = offset & 0xFF;
    crtc[0x14] = 0x60;			/* double words, count by 4 */
    crtc[0x15] = (vd - 1) & 0xFF;
    crtc[0x16] = (vt - 1) & 0xFF;
    crtc[0x17] = 0xAB;
    crtc[0x18] = 0xFF;

    misc = 0x23 | ((clk & 3) << 2) | (m->hneg ? 0x40 : 0) | (m->vneg ? 0x80 : 0);

    OUTB(ET_KEY1, 0x03);
    OUTB(ET_KEY2, 0xA0);

    /* the picture off while the timing changes */
    cd2WrIdx(VGA_SEQ_I, 0x00, 0x01);	/* synchronous reset */
    OUTB(VGA_MISC_W, misc);
    cd2WrIdx(VGA_CRTC_I, ET_CR_COMPAT,
	     (cd2RdIdx(VGA_CRTC_I, ET_CR_COMPAT) & ~0x02) | ((clk & 4) >> 1));
    cd2WrIdx(VGA_SEQ_I, 0x01, 0x21);	/* 8-dot characters, screen off */
    cd2WrIdx(VGA_SEQ_I, 0x02, 0x0F);
    cd2WrIdx(VGA_SEQ_I, 0x03, 0x00);
    cd2WrIdx(VGA_SEQ_I, 0x04, 0x0E);	/* chain 4, more than 64K */
    cd2WrIdx(VGA_SEQ_I, ET_SR_AUX, 0xBC);
    cd2WrIdx(VGA_SEQ_I, 0x00, 0x03);

    /* CRTC 0-7 open, then all of them */
    cd2WrIdx(VGA_CRTC_I, 0x11, cd2RdIdx(VGA_CRTC_I, 0x11) & 0x7F);
    for (i = 0; i <= 0x18; i++)
	cd2WrIdx(VGA_CRTC_I, i, crtc[i]);
    cd2WrIdx(VGA_CRTC_I, ET_CR_START, 0x00);
    cd2WrIdx(VGA_CRTC_I, ET_CR_OVFHI, 0x10 |
	     ((vss & 0x400) >> 7) | (((vd - 1) & 0x400) >> 8) |
	     (((vt - 2) & 0x400) >> 9) | ((vss & 0x400) >> 10));
    cd2WrIdx(VGA_CRTC_I, ET_CR_HOVF, ((ht - 5) & 0x100) >> 8 |
	     ((hd - 1) & 0x100) >> 6 | (hss & 0x100) >> 4 |
	     (offset & 0x100) >> 1);

    /* graphics controller: 256 colours, all planes, no logic */
    for (i = 0; i <= 4; i++)
	cd2WrIdx(VGA_GDC_I, i, 0x00);
    cd2WrIdx(VGA_GDC_I, 0x05, 0x40);
    cd2WrIdx(VGA_GDC_I, 0x06, 0x05);
    cd2WrIdx(VGA_GDC_I, 0x07, 0x0F);
    cd2WrIdx(VGA_GDC_I, 0x08, 0xFF);

    /* attribute controller: the identity palette, graphics, 8-bit pixels */
    for (i = 0; i < 16; i++)
	cd2WrAtc(i, i);
    cd2WrAtc(0x10, 0x01);
    cd2WrAtc(0x11, 0x00);
    cd2WrAtc(0x12, 0x0F);
    cd2WrAtc(0x13, 0x00);
    cd2WrAtc(0x14, 0x00);
    cd2WrAtc(ET_ATC_MISC, cd2RdAtc(ET_ATC_MISC) & ~0x30);	/* not 16 bpp */

    OUTB(ET_SEG, 0x00);
    OUTB(ET_SEGHI, 0x00);
    cd2WrIdx(VGA_CRTC_I, ET_CR_VSCFG1,
	     cd2RdIdx(VGA_CRTC_I, ET_CR_VSCFG1) | CD2_LINEAR);

    /*
     * The RAMDAC: 8 bits a pixel through the palette. Four reads of the
     * pixel mask open the HiColor DAC's command register (AT&T 20C491,
     * as on the Crazy Dots II); the next write sets it: 0, or 2 for the
     * 8-bit palette. A DAC without one takes the write as the mask,
     * which is set again after.
     */
    (void)INB(VGA_DAC_WI);
    for (i = 0; i < 4; i++)
	(void)INB(VGA_DAC_MASK);
    OUTB(VGA_DAC_MASK, cd2Dac6 ? 0x00 : 0x02);
    (void)INB(VGA_DAC_WI);
    OUTB(VGA_DAC_MASK, 0xFF);

    OUTB(VGA_ATC, 0x20);			/* the palette to the screen */
    cd2WrIdx(VGA_SEQ_I, 0x01, 0x01);	/* screen on */
}

/*
 * Colormap: PseudoColor, 256 entries, 8 bits a primary (the Crazy Dots
 * II's palette, as NVDI writes it), or 6 with -dac6.
 */
static void
cd2UpdateColormap(cmap, first, n)
    ColormapPtr	cmap;
    int		first, n;
{
    register int i;
    register Entry *pent;
    unsigned short r, g, b;
    int sh = cd2Dac6 ? 10 : 8;

    OUTB(VGA_DAC_WI, first);
    for (i = first, pent = &cmap->red[first]; i < first + n; i++, pent++) {
	if (pent->fShared) {
	    r = pent->co.shco.red->color;
	    g = pent->co.shco.green->color;
	    b = pent->co.shco.blue->color;
	} else {
	    r = pent->co.local.red;
	    g = pent->co.local.green;
	    b = pent->co.local.blue;
	}
	OUTB(VGA_DAC_D, r >> sh);
	OUTB(VGA_DAC_D, g >> sh);
	OUTB(VGA_DAC_D, b >> sh);
    }
}

static void
cd2InstallColormap(cmap)
    ColormapPtr	cmap;
{
    ColormapPtr old = cd2InstalledMap;

    if (cmap == old)
	return;
    if (old)
	WalkTree(old->pScreen, TellLostMap, (char *)&old->mid);
    cd2InstalledMap = cmap;
    cd2UpdateColormap(cmap, 0, cmap->pVisual->ColormapEntries);
    WalkTree(cmap->pScreen, TellGainedMap, (char *)&cmap->mid);
}

static void
cd2UninstallColormap(cmap)
    ColormapPtr	cmap;
{
    if (cmap == cd2InstalledMap) {
	Colormap defMapID = cmap->pScreen->defColormap;

	if (cmap->mid != defMapID) {
	    ColormapPtr defMap = (ColormapPtr)LookupIDByType(defMapID, RT_COLORMAP);

	    if (defMap)
		(*cmap->pScreen->InstallColormap)(defMap);
	}
    }
}

static int
cd2ListInstalledColormaps(pScreen, pCmapList)
    ScreenPtr	pScreen;
    Colormap	*pCmapList;
{
    *pCmapList = cd2InstalledMap->mid;
    return 1;
}

static void
cd2StoreColors(pmap, ndef, pdefs)
    ColormapPtr	pmap;
    int		ndef;
    xColorItem	*pdefs;
{
    int i;

    if (pmap != cd2InstalledMap)
	return;
    for (i = 0; i < ndef; i++)
	cd2UpdateColormap(pmap, (int)pdefs[i].pixel, 1);
}

/* The picture off for good: every palette entry black. */
static void
cd2DisplayOff()
{
    int i;

    if (!cd2Reg)
	return;
    OUTB(VGA_DAC_WI, 0);
    for (i = 0; i < 3 * 256; i++)
	OUTB(VGA_DAC_D, 0);
}

/* The screen saver: the sequencer's screen-off bit. */
static Bool
cd2SaveScreen(pScreen, on)
    ScreenPtr	pScreen;
    Bool	on;
{
    if (on == SCREEN_SAVER_FORCER)
	SetTimeSinceLastInputEvent();
    else
	cd2WrIdx(VGA_SEQ_I, 0x01, on == SCREEN_SAVER_ON ? 0x21 : 0x01);
    return TRUE;
}

static void cd2LendPoll();

/* input, as Xatw takes it (atwIo.c) */
static void
cd2BlockHandler(index, blockData, pTimeout, pReadmask)
    int		index;
    pointer	blockData, pTimeout, pReadmask;
{
    cd2LendPoll(pTimeout);
}

static void
cd2WakeupHandler(index, blockData, result, pReadmask)
    int		index;
    pointer	blockData;
    unsigned long result;
    pointer	pReadmask;
{
    long *mask = (long *)pReadmask;

    if ((long)result > 0 && atwIkbdFd >= 0 &&
	(mask[atwIkbdFd / 32] & (1L << (atwIkbdFd % 32))))
	atwReadInput();
}

static Bool
cd2ScreenInit(index, pScreen, argc, argv)
    int		index;
    ScreenPtr	pScreen;
    int		argc;
    char	**argv;
{
    struct cd2Mode *m = cd2Mode;
    int i;

    /* black, then the screen cleared to pixel 0 */
    OUTB(VGA_DAC_WI, 0);
    for (i = 0; i < 3 * 256; i++)
	OUTB(VGA_DAC_D, 0);
    memset((char *)cd2Mem, 0, (long)m->w * m->h);

    pScreen->SaveScreen = cd2SaveScreen;
    if (!cfbScreenInit(pScreen, (pointer)cd2Mem, m->w, m->h, 75, 75, m->w))
	return FALSE;
    pScreen->InstallColormap = cd2InstallColormap;
    pScreen->UninstallColormap = cd2UninstallColormap;
    pScreen->ListInstalledColormaps = cd2ListInstalledColormaps;
    pScreen->StoreColors = cd2StoreColors;
    pScreen->BlockHandler = cd2BlockHandler;
    pScreen->WakeupHandler = cd2WakeupHandler;

    if (!miDCInitialize(pScreen, &atwPointerScreenFuncs))
	return FALSE;
    cd2InstalledMap = NULL;
    return cfbCreateDefColormap(pScreen);
}

/* As Xatw: 16 MB of data is not enough for a busy server (atwInit.c). */
static void
cd2DataLimit()
{
    static int res[] = { RLIMIT_DATA, RLIMIT_VMEM };
    struct rlimit rl;
    rlim_t want = 128UL << 20;
    int i;

    for (i = 0; i < 2; i++) {
	if (getrlimit(res[i], &rl) != 0 || rl.rlim_cur >= want)
	    continue;
	rl.rlim_cur = want;
	if (rl.rlim_max < want)
	    rl.rlim_max = want;
	setrlimit(res[i], &rl);
    }
}

void
InitOutput(pScreenInfo, argc, argv)
    ScreenInfo	*pScreenInfo;
    int		argc;
    char	**argv;
{
    int i;

    cd2DataLimit();
    if (!cd2Reg && !cd2MapCard())
	FatalError("cd2: no Crazy Dots II found\n");
    if (!cd2Mode) {
	for (i = 0; i < CD2_NMODES; i++)
	    if (cd2Modes[i].w == cd2WantW && cd2Modes[i].h == cd2WantH)
		cd2Mode = &cd2Modes[i];
	if (!cd2Mode)
	    FatalError("cd2: no mode %dx%d (-listmodes shows them)\n",
		       cd2WantW, cd2WantH);
	cd2SetMode(cd2Mode);
	cd2MemProbe();
	if ((unsigned long)cd2Mode->w * cd2Mode->h > cd2MemSize)
	    FatalError("cd2: %dx%d needs more than the card's %d MB\n",
		       cd2Mode->w, cd2Mode->h, (int)(cd2MemSize >> 20));
	cd2AtwMode.width = cd2Mode->w;
	cd2AtwMode.height = cd2Mode->h;
	cd2AtwMode.bpp = 8;
	atwScreen.mode = &cd2AtwMode;
	atwScreen.vt = 0;
	atwScreen.active = 1;
	ErrorF("cd2: Crazy Dots II (ET4000, %d MB), %dx%d at 8 bpp\n",
	       (int)(cd2MemSize >> 20), cd2Mode->w, cd2Mode->h);
    }

    pScreenInfo->imageByteOrder = IMAGE_BYTE_ORDER;
    pScreenInfo->bitmapScanlineUnit = BITMAP_SCANLINE_UNIT;
    pScreenInfo->bitmapScanlinePad = BITMAP_SCANLINE_PAD;
    pScreenInfo->bitmapBitOrder = BITMAP_BIT_ORDER;
    pScreenInfo->numPixmapFormats = NUMFORMATS;
    for (i = 0; i < NUMFORMATS; i++)
	pScreenInfo->formats[i] = formats[i];

    if (AddScreen(cd2ScreenInit, argc, argv) < 0)
	FatalError("cd2: screen initialisation failed\n");
    pScreenInfo->numScreens = 1;
}

void
InitInput(argc, argv)
    int		argc;
    char	**argv;
{
    DevicePtr p, k;

    p = AddInputDevice(atwMouseProc, TRUE);
    k = AddInputDevice(atwKbdProc, TRUE);
    if (!p || !k)
	FatalError("cd2: cannot create the input devices\n");
    RegisterPointerDevice(p);
    RegisterKeyboardDevice(k);
    miRegisterPointerDevice(screenInfo.screens[0], p);
    if (!mieqInit(k, p))
	FatalError("cd2: cannot initialise the input queue\n");
}

void
OsVendorInit()
{
    cd2DataLimit();
}

void
AbortDDX()
{
    cd2DisplayOff();
}

void
ddxGiveUp()
{
    /* the system is going down: the picture that says so stays (Xreset) */
    if (access("/etc/opt/sp1/going-down", 0) == 0)
	return;
    cd2DisplayOff();
}

/* atwIo.c's -vt switching: Xcd2 has none (atwScreen.vt is 0) */
void atwVtSwitch(n) int n; { }

/*
 * Ctrl+Alt+F10 lends the keyboard and mouse to the console on the TT's own
 * screen, as Xatw and Xnova do (../atw/atwVt.c, whose rules these are):
 * Xcd2 closes /dev/ikbd and the console gets the keys; the card goes on
 * showing X. They come back when the console user logs out, when nobody
 * has logged in there after a minute, or when /tmp/.atwkbd is newer than
 * the loan (atwkbd). The marker is only looked at, never opened.
 */
#define CD2_KBD_FILE	"/tmp/.atwkbd"
#define CD2_LEND_WAIT	60
int atwLendAlways = 1;
static int	cd2Lend;	/* Ctrl+Alt+F10 pressed: lend it at the next block */
static time_t	cd2Lent;	/* when it was lent, 0 = it is ours */
static int	cd2Login;	/* someone was logged in on the console since */
static int	cd2Tick;

void
atwVtConsole()
{
    if (!cd2Lent)
	cd2Lend = 1;
}

/* someone logged in on the console? (compare devices: utmp names the
 * console by whichever of its device names the login used) */
static int
cd2ConsoleUser()
{
    struct utmp *u;
    struct stat con, st;
    char path[5 + sizeof(u->ut_line) + 1];
    int found = 0;

    if (stat("/dev/console", &con) < 0)
	return 0;
    setutent();
    while ((u = getutent()) != NULL) {
	if (u->ut_type != USER_PROCESS)
	    continue;
	strcpy(path, "/dev/");
	strncat(path, u->ut_line, sizeof(u->ut_line));
	if (stat(path, &st) == 0 && (st.st_mode & S_IFMT) == S_IFCHR &&
	    st.st_rdev == con.st_rdev)
	    found = 1;
    }
    endutent();
    return found;
}

static void
cd2ConsoleSay(msg)
    char *msg;
{
    int fd = open("/dev/console", O_WRONLY | O_NOCTTY | O_NDELAY);

    if (fd >= 0) {
	write(fd, msg, strlen(msg));
	close(fd);
    }
}

static void
cd2TakeInput(why)
    char *why;
{
    ErrorF("cd2: the keyboard back from the console: %s\n", why);
    cd2Lent = 0;
    atwInputOn();
}

/* from the block handler: lend, or once a second while lent, take back */
static void
cd2LendPoll(pTimeout)
    pointer pTimeout;
{
    static struct timeval tv;
    struct timeval **tvp = (struct timeval **)pTimeout;
    struct stat st;
    time_t now;

    if (cd2Lend) {
	cd2Lend = 0;
	atwKeysReleaseAll();
	atwInputOff();
	cd2Lent = time((time_t *)0);
	cd2Login = cd2ConsoleUser();
	cd2Tick = 0;
	ErrorF("cd2: Ctrl+Alt+F10: the keyboard lent to the console%s\n",
	       cd2Login ? " (someone is logged in there)" : "");
	cd2ConsoleSay("\r\nThe keyboard is here now (Ctrl+Alt+F10 on the Crazy Dots' X screen).\r\n"
		      "Logging out, or atwkbd, gives it back to X; so does a minute without a login.\r\n");
    }
    if (!cd2Lent)
	return;
    /* (wake every 200 ms while lent: nothing else will) */
    if (tvp && (*tvp == NULL || (*tvp)->tv_sec > 0 || (*tvp)->tv_usec > 200000)) {
	tv.tv_sec = 0;
	tv.tv_usec = 200000;
	*tvp = &tv;
    }
    if (++cd2Tick < 5)
	return;
    cd2Tick = 0;
    now = time((time_t *)0);
    if (stat(CD2_KBD_FILE, &st) == 0 && st.st_mtime >= cd2Lent)
	cd2TakeInput("atwkbd");
    else if (cd2ConsoleUser())
	cd2Login = 1;
    else if (cd2Login)
	cd2TakeInput("logged out");
    else if (now - cd2Lent >= CD2_LEND_WAIT)
	cd2TakeInput("no login within a minute");
}

/*
 * -mode WxH       640x480, 800x600, 1024x768 (the default), 1152x864,
 *                 1280x1024 or 1600x1200 (these two need 2 MB)
 * -clock N        the ET4000's clock select lines, 0-7 (default: the
 *                 mode's, for the Clocks line in the comment above)
 * -dac6           load the palette with 6 bits a primary
 * -listmodes      print the modes and exit
 * -probe          exit 0 if an ET4000 answers at 0xFEBF0000, 1 if not
 */
int
ddxProcessArgument(argc, argv, i)
    int		argc;
    char	**argv;
    int		i;
{
    int j;

    if (strcmp(argv[i], "-mode") == 0 && i + 1 < argc) {
	if (sscanf(argv[i + 1], "%dx%d", &cd2WantW, &cd2WantH) != 2) {
	    ErrorF("cd2: -mode wants WxH, not %s\n", argv[i + 1]);
	    return 0;
	}
	return 2;
    }
    if (strcmp(argv[i], "-clock") == 0 && i + 1 < argc) {
	cd2Clock = atoi(argv[i + 1]) & 7;
	return 2;
    }
    if (strcmp(argv[i], "-dac6") == 0) {
	cd2Dac6 = 1;
	return 1;
    }
    if (strcmp(argv[i], "-probe") == 0) {
	j = cd2MapCard();
	ErrorF("cd2: %s\n", j ? "Crazy Dots II (ET4000) found" : "no Crazy Dots II");
	exit(j ? 0 : 1);
    }
    if (strcmp(argv[i], "-listmodes") == 0) {
	for (j = 0; j < CD2_NMODES; j++)
	    ErrorF("  -mode %dx%d  (8 bpp%s)\n", cd2Modes[j].w, cd2Modes[j].h,
		   (long)cd2Modes[j].w * cd2Modes[j].h > 0x100000L ? ", 2 MB" : "");
	exit(0);
    }
    return 0;
}

void
ddxUseMsg()
{
    ErrorF("-mode WxH              video mode (default 1024x768; -listmodes)\n");
    ErrorF("-clock N               the ET4000's clock select lines, 0-7\n");
    ErrorF("-dac6                  6 bits a primary in the palette\n");
    ErrorF("-listmodes             list the modes and exit\n");
    ErrorF("-probe                 exit 0 if the card is there, else 1\n");
}
