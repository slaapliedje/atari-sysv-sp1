/*
 * novaInit.c - screen side of Xnova, the X11R6.3 server for a Nova
 * graphics card with an ATI Mach64 GX in a TT (see nova.h).
 *
 * cfb draws 8 bits per pixel into a copy of the screen in main memory.
 * After the server has handled its clients, before it waits again
 * (novaFlush, a registered block handler, so it runs after the software
 * cursor is back on), the rows that novaShadow.c saw change are compared
 * with what the card was last sent, and the bytes that differ are
 * written through the 64 KB the two small apertures give.
 *
 * The card is set up from power-up, as EmuTOS does (bios/nova.c), then
 * put in its accelerator mode: the CRTC from VESA timings, the pixel
 * clock programmed into the ICS2595, the ATI-68860 DAC in 8 bpp mode.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/mman.h>
#include <sys/resource.h>

#include "atw.h"
#include "servermd.h"
#include "screenint.h"
#include "colormapst.h"
#include "resource.h"
#include "regionstr.h"
#include "mi.h"
#include "windowstr.h"
#include "cursorstr.h"
#include "nova.h"

extern int TellLostMap(), TellGainedMap();
extern Bool cfbScreenInit(), cfbCreateDefColormap();
extern Bool RegisterBlockAndWakeupHandlers();

atwScreenRec	atwScreen;	/* for atwIo.c: vt 0, always on show */

static volatile unsigned char *novaReg;	/* ISA I/O */
static volatile unsigned char *novaWin;	/* ISA A0000-AFFFF */
static unsigned char *novaShadowFb;	/* what cfb draws */
static unsigned char *novaSent;		/* what the card holds */
static int	novaPage = -1;		/* the 32 KB page at A0000 */
static int	novaCopyWidth = 4;	/* -copy8 / -copy16 */
static int	novaDac;
static int	novaDebug;		/* NOVA_DEBUG set: log every flush */
static ColormapPtr novaInstalledMap;

#define REG(p)	novaReg[p]

/*
 * Modes: VESA DMT 60 Hz, 8 bits per pixel. 1 MB of video memory is all
 * the set-up asks for (MEM_CNTL), which 1024x768 fits.
 */
static struct novaMode {
    int		w, h, khz;
    int		hfp, hsy, hbp, vfp, vsy, vbp;
    int		hpos, vpos;		/* sync polarity: 1 = positive */
} novaModes[] = {
    {  640, 480, 25175, 16,  96,  48, 10, 2, 33, 0, 0 },
    {  800, 600, 40000, 40, 128,  88,  1, 4, 23, 1, 1 },
    { 1024, 768, 65000, 24, 136, 160,  3, 6, 29, 0, 0 },
};
#define NOVA_NMODES	(sizeof novaModes / sizeof novaModes[0])

static struct novaMode *novaMode;
static atwModeRec novaAtwMode;		/* width and height, for atwIo.c */
static int	novaWantW = 1024, novaWantH = 768;

static PixmapFormatRec formats[] = {
    { 1, 1, BITMAP_SCANLINE_PAD },
    { 8, 8, BITMAP_SCANLINE_PAD },
};
#define NUMFORMATS (sizeof formats / sizeof formats[0])

static void
wr32(port, v)
    int port;
    unsigned long v;
{
    REG(port) = v;
    REG(port + 1) = v >> 8;
    REG(port + 2) = v >> 16;
    REG(port + 3) = v >> 24;
}

/* about 20 microseconds between the clock chip's bits (EmuTOS): each
 * read goes out over the VME bus and the ISA one */
static void
novaDelay()
{
    int i;
    volatile unsigned char c;

    for (i = 0; i < 20; i++)
	c = REG(M64_CONFIG_CHIP_ID);
}

/*
 * The ICS2595: a 20-bit word, bit 0 first, clocked on FS3 with the data
 * on FS2 (CLOCK_CNTL bits 3 and 2), STROBE (bit 6) held. START 0, R/W 0,
 * the location L (0-15 pixel clocks, 16-19 memory clocks), N, EXTFREQ 0,
 * the post divider D, two stop bits. f = 14.31818 MHz * (N + 257) / 46 / d,
 * d = 8, 4, 2, 1 for D = 0..3.
 */
#define CLK_FS2(x)	((x) << 2)
#define CLK_FS3(x)	((x) << 3)
#define CLK_STROBE	0x40

static void
novaProgClock(word)
    unsigned long word;
{
    REG(M64_CLOCK_CNTL) = CLK_FS2(0) | CLK_FS3(0) | CLK_STROBE;
    novaDelay();
    REG(M64_CLOCK_CNTL) = CLK_FS2(1) | CLK_FS3(0) | CLK_STROBE;
    novaDelay();
    while (word) {
	REG(M64_CLOCK_CNTL) = CLK_FS2(word & 1) | CLK_FS3(0) | CLK_STROBE;
	novaDelay();
	REG(M64_CLOCK_CNTL) = CLK_FS2(word & 1) | CLK_FS3(1) | CLK_STROBE;
	novaDelay();
	word >>= 1;
    }
}

/* the word for location loc at khz, or 0 if out of range */
static unsigned long
novaClockWord(loc, khz)
    int loc, khz;
{
    static int div[4] = { 8, 4, 2, 1 };
    long best = -1, err;
    int d, n, bd = 0, bn = 0;

    for (d = 0; d < 4; d++)
	for (n = 0; n < 256; n++) {
	    /* 14318.18 kHz * (n + 257) / 46 / div */
	    err = (long)(1431818L * (n + 257) / (46L * div[d] * 100L)) - khz;
	    if (err < 0)
		err = -err;
	    if (best < 0 || err < best) {
		best = err; bd = d; bn = n;
	    }
	}
    if (best > khz / 100)		/* more than 1% off */
	return 0;
    return (3UL << 18) | ((unsigned long)bd << 16) | ((unsigned long)bn << 7) |
	((unsigned long)loc << 2);
}

#define NOVA_VCLK	4		/* the pixel clock location used */
#define NOVA_MCLK40	0xE004CUL	/* MCLK3 = 40 MHz (EmuTOS) */

/* Map the card through /dev/mem and check it is a Mach64 GX. */
static Bool
novaMapCard()
{
    int fd;
    caddr_t p;

    fd = open("/dev/mem", O_RDWR);
    if (fd < 0) {
	ErrorF("nova: cannot open /dev/mem (errno %d)\n", errno);
	return FALSE;
    }
    p = mmap((caddr_t)0, NOVA_REG_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED,
	     fd, (off_t)NOVA_REG_PHYS);
    if (p == (caddr_t)-1) {
	ErrorF("nova: nothing at %lx (errno %d)\n", NOVA_REG_PHYS, errno);
	return FALSE;
    }
    novaReg = (volatile unsigned char *)p;
    p = mmap((caddr_t)0, NOVA_WIN_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED,
	     fd, (off_t)NOVA_WIN_PHYS);
    if (p == (caddr_t)-1) {
	ErrorF("nova: no memory window at %lx (errno %d)\n", NOVA_WIN_PHYS, errno);
	return FALSE;
    }
    novaWin = (volatile unsigned char *)p;
    close(fd);

    if (REG(M64_CONFIG_CHIP_ID) != M64_GX_CHIP_ID) {
	ErrorF("nova: no Mach64 GX (chip id %02x)\n", REG(M64_CONFIG_CHIP_ID));
	return FALSE;
    }
    REG(M64_SCRATCH_REG1) = 0x55;
    if (REG(M64_SCRATCH_REG1) != 0x55) {
	ErrorF("nova: the Mach64's scratch register does not hold a value\n");
	return FALSE;
    }
    REG(M64_SCRATCH_REG1) = 0;
    return TRUE;
}

/* The page at A0000 is p, at A8000 p + 1: 64 KB of video memory in a row. */
static void
novaSetPage(p)
    int p;
{
    if (p == novaPage)
	return;
    REG(M64_MEM_VGA_WP_SEL) = p;
    REG(M64_MEM_VGA_WP_SEL + 2) = p + 1;
    REG(M64_MEM_VGA_RP_SEL) = p;
    REG(M64_MEM_VGA_RP_SEL + 2) = p + 1;
    novaPage = p;
}

/* n bytes from src to video memory at off; off and n multiples of 4 */
static void
novaCardWrite(off, src, n)
    unsigned long off;
    unsigned char *src;
    unsigned long n;
{
    unsigned long in, chunk;

    while (n > 0) {
	novaSetPage((int)(off >> 15));
	in = off & 0x7FFF;
	chunk = 0x10000 - in;
	if (chunk > n)
	    chunk = n;
	if (novaCopyWidth == 4) {
	    volatile unsigned long *d = (volatile unsigned long *)(novaWin + in);
	    unsigned long *s = (unsigned long *)src, k = chunk >> 2;

	    while (k-- > 0)
		*d++ = *s++;
	} else if (novaCopyWidth == 2) {
	    volatile unsigned short *d = (volatile unsigned short *)(novaWin + in);
	    unsigned short *s = (unsigned short *)src;
	    unsigned long k = chunk >> 1;

	    while (k-- > 0)
		*d++ = *s++;
	} else {
	    volatile unsigned char *d = novaWin + in;
	    unsigned char *s = src;
	    unsigned long k = chunk;

	    while (k-- > 0)
		*d++ = *s++;
	}
	off += chunk;
	src += chunk;
	n -= chunk;
    }
}

/*
 * Send what changed: every damaged row, from the first longword that
 * differs from what the card holds to the last.
 */
static void
novaFlush()
{
    int w = novaMode->w, y, x1, x2;
    unsigned long *s, *t;
    int a, b, i;
    long sent = 0;

    if (novaDamage.x2 <= novaDamage.x1)
	return;
    x1 = novaDamage.x1 >> 2;
    x2 = (novaDamage.x2 + 3) >> 2;
    for (y = novaDamage.y1; y < novaDamage.y2; y++) {
	s = (unsigned long *)(novaShadowFb + (long)y * w);
	t = (unsigned long *)(novaSent + (long)y * w);
	for (a = x1; a < x2 && s[a] == t[a]; a++)
	    ;
	if (a == x2)
	    continue;
	for (b = x2 - 1; s[b] == t[b]; b--)
	    ;
	for (i = a; i <= b; i++)
	    t[i] = s[i];
	novaCardWrite((unsigned long)y * w + a * 4, (unsigned char *)(s + a),
		      (unsigned long)(b - a + 1) * 4);
	sent += (long)(b - a + 1) * 4;
    }
    if (novaDebug)
	ErrorF("nova: flush %d,%d-%d,%d: %ld bytes\n", novaDamage.x1, novaDamage.y1,
	       novaDamage.x2, novaDamage.y2, sent);
    novaDamage.x1 = novaDamage.x2 = 0;
}

/* Power-up to accelerator mode at m. */
static Bool
novaSetMode(m)
    struct novaMode *m;
{
    int hd = m->w / 8, hss = (m->w + m->hfp) / 8, hsw = m->hsy / 8;
    int ht = (m->w + m->hfp + m->hsy + m->hbp) / 8;
    int vss = m->h + m->vfp, vt = m->h + m->vfp + m->vsy + m->vbp;
    unsigned long clk = novaClockWord(NOVA_VCLK, m->khz);

    if (!clk) {
	ErrorF("nova: no pixel clock near %d kHz\n", m->khz);
	return FALSE;
    }

    /* the card set up as EmuTOS does it (bios/nova.c, init_mach64) */
    REG(M64_BUS_CNTL) = 0xF1;
    REG(M64_BUS_CNTL + 1) = 0x20;		/* 16-bit cycles */
    REG(M64_BUS_CNTL + 2) = 0x0E;
    REG(M64_BUS_CNTL + 3) = 0x89;
    REG(M64_CRTC_INT_CNTL) = 0;
    REG(M64_CRTC_INT_CNTL + 1) = 0;
    REG(M64_CRTC_GEN_CNTL) = 0x00;
    REG(M64_CRTC_GEN_CNTL + 1) = 0x02;		/* 8 bpp */
    REG(M64_CRTC_GEN_CNTL + 3) = 0x00;		/* CRTC off */
    wr32(M64_GEN_TEST_CNTL, 0);
    REG(M64_MEM_CNTL) = 0xF1;			/* 1 MB */
    REG(M64_MEM_CNTL + 1) = 0x01;
    REG(M64_CONFIG_CNTL) = 0x04;		/* small apertures, no linear one */
    REG(M64_CONFIG_CNTL + 1) = 0x00;
    REG(M64_DAC_CNTL) = 0x00;
    REG(M64_DAC_CNTL + 1) = 0x20;		/* DAC ports open, 6-bit */
    novaDac = REG(M64_DAC_CNTL + 2) & 7;
    if (novaDac != M64_DAC_ATI68860) {
	ErrorF("nova: DAC type %d; only the ATI-68860 (5) is supported\n", novaDac);
	return FALSE;
    }

    REG(M64_CRTC_GEN_CNTL + 3) = 0x03;		/* accelerator mode */
    novaProgClock(clk);
    novaProgClock(NOVA_MCLK40);
    REG(M64_CLOCK_CNTL) = NOVA_VCLK | CLK_STROBE;	/* CLOCK_SEL, divide by 1 */

    REG(VGA_SETUP) = 0x10;			/* enable the card (EmuTOS) */
    REG(VGA_SETUP_CONTROL) = 0x01;
    REG(VGA_SETUP) = 0x08;
    REG(VGA_GDC_I) = 6;				/* memory at A0000-AFFFF */
    REG(VGA_GDC_D) = 0x05;

    /* the 68860's registers 8-11 (RS3:RS2 = 2): output 0x1D, graphics
     * mode 0x83 = 8 bpp through the palette, device set-up 0x02 */
    REG(M64_DAC_CNTL) = 0x02;
    REG(M64_DAC_REGS + 2) = 0x1D;
    REG(M64_DAC_REGS + 3) = 0x83;
    REG(M64_DAC_REGS) = 0x02;
    REG(M64_DAC_CNTL) = 0x00;
    REG(M64_DAC_REGS + 2) = 0xFF;		/* pixel mask */

    /* the CRTC: characters of 8 pixels, totals and positions minus one */
    wr32(M64_CRTC_H_TOTAL_DISP, (unsigned long)(hd - 1) << 16 | (ht - 1));
    wr32(M64_CRTC_H_SYNC_STRT_WID, (unsigned long)(hss - 1) |
	 (unsigned long)hsw << 16 | (m->hpos ? 0 : 1UL << 21));
    wr32(M64_CRTC_V_TOTAL_DISP, (unsigned long)(m->h - 1) << 16 | (vt - 1));
    wr32(M64_CRTC_V_SYNC_STRT_WID, (unsigned long)(vss - 1) |
	 (unsigned long)m->vsy << 16 | (m->vpos ? 0 : 1UL << 21));
    wr32(M64_CRTC_OFF_PITCH, (unsigned long)(m->w / 8) << 22);
    REG(M64_CRTC_GEN_CNTL) = 0x00;
    REG(M64_CRTC_GEN_CNTL + 1) = 0x02;		/* 8 bpp */
    REG(M64_CRTC_GEN_CNTL + 2) = 0x00;
    REG(M64_CRTC_GEN_CNTL + 3) = 0x03;		/* EXT_DISP_EN, CRTC_EN */
    novaPage = -1;
    return TRUE;
}

/*
 * Colormap: PseudoColor, 256 entries, 6 bits a primary.
 */
static void
novaUpdateColormap(cmap, first, n)
    ColormapPtr	cmap;
    int		first, n;
{
    register int i;
    register Entry *pent;
    unsigned short r, g, b;

    REG(M64_DAC_REGS) = first;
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
	REG(M64_DAC_REGS + 1) = r >> 10;
	REG(M64_DAC_REGS + 1) = g >> 10;
	REG(M64_DAC_REGS + 1) = b >> 10;
    }
}

static void
novaInstallColormap(cmap)
    ColormapPtr	cmap;
{
    ColormapPtr old = novaInstalledMap;

    if (cmap == old)
	return;
    if (old)
	WalkTree(old->pScreen, TellLostMap, (char *)&old->mid);
    novaInstalledMap = cmap;
    novaUpdateColormap(cmap, 0, cmap->pVisual->ColormapEntries);
    WalkTree(cmap->pScreen, TellGainedMap, (char *)&cmap->mid);
}

static void
novaUninstallColormap(cmap)
    ColormapPtr	cmap;
{
    if (cmap == novaInstalledMap) {
	Colormap defMapID = cmap->pScreen->defColormap;

	if (cmap->mid != defMapID) {
	    ColormapPtr defMap = (ColormapPtr)LookupIDByType(defMapID, RT_COLORMAP);

	    if (defMap)
		(*cmap->pScreen->InstallColormap)(defMap);
	}
    }
}

static int
novaListInstalledColormaps(pScreen, pCmapList)
    ScreenPtr	pScreen;
    Colormap	*pCmapList;
{
    *pCmapList = novaInstalledMap->mid;
    return 1;
}

static void
novaStoreColors(pmap, ndef, pdefs)
    ColormapPtr	pmap;
    int		ndef;
    xColorItem	*pdefs;
{
    int i;

    if (pmap != novaInstalledMap)
	return;
    for (i = 0; i < ndef; i++)
	novaUpdateColormap(pmap, (int)pdefs[i].pixel, 1);
}

/* The picture off for good: every palette entry black. */
static void
novaDisplayOff()
{
    int i;

    if (!novaReg)
	return;
    REG(M64_DAC_REGS) = 0;
    for (i = 0; i < 3 * 256; i++)
	REG(M64_DAC_REGS + 1) = 0;
}

static Bool
novaSaveScreen(pScreen, on)
    ScreenPtr	pScreen;
    Bool	on;
{
    return FALSE;
}

/* input, as Xatw takes it (atwIo.c) */
static void
novaBlockHandler(index, blockData, pTimeout, pReadmask)
    int		index;
    pointer	blockData, pTimeout, pReadmask;
{
}

static void
novaWakeupHandler(index, blockData, result, pReadmask)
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

/* after every screen's block handler, so after the cursor is drawn */
static void
novaFlushHandler(blockData, pTimeout, pReadmask)
    pointer blockData, pTimeout, pReadmask;
{
    novaFlush();
}

static void
novaNoWakeup(blockData, result, pReadmask)
    pointer blockData, pReadmask;
    unsigned long result;
{
}

static Bool
novaScreenInit(index, pScreen, argc, argv)
    int		index;
    ScreenPtr	pScreen;
    int		argc;
    char	**argv;
{
    struct novaMode *m = novaMode;
    long size = (long)m->w * m->h;
    int i;

    if (!novaShadowFb) {
	novaShadowFb = (unsigned char *)xalloc(size);
	novaSent = (unsigned char *)xalloc(size);
	if (!novaShadowFb || !novaSent)
	    return FALSE;
	if (!novaSetMode(m))
	    return FALSE;
	/* black, then the screen cleared to pixel 0 */
	REG(M64_DAC_REGS) = 0;
	for (i = 0; i < 3 * 256; i++)
	    REG(M64_DAC_REGS + 1) = 0;
	memset(novaSent, 0, size);
	novaCardWrite(0UL, novaSent, (unsigned long)size);
    }
    memset(novaShadowFb, 0, size);
    /* dix forgets these at every server reset (dix/main.c) */
    if (!RegisterBlockAndWakeupHandlers(novaFlushHandler, novaNoWakeup, (pointer)0))
	return FALSE;

    pScreen->SaveScreen = novaSaveScreen;
    if (!cfbScreenInit(pScreen, (pointer)novaShadowFb, m->w, m->h, 75, 75, m->w))
	return FALSE;
    pScreen->InstallColormap = novaInstallColormap;
    pScreen->UninstallColormap = novaUninstallColormap;
    pScreen->ListInstalledColormaps = novaListInstalledColormaps;
    pScreen->StoreColors = novaStoreColors;
    pScreen->BlockHandler = novaBlockHandler;
    pScreen->WakeupHandler = novaWakeupHandler;

    if (!novaShadowInit(pScreen, m->w, m->h))
	return FALSE;
    if (!miDCInitialize(pScreen, &atwPointerScreenFuncs))
	return FALSE;
    novaInstalledMap = NULL;
    return cfbCreateDefColormap(pScreen);
}

/* As Xatw: 16 MB of data is not enough for a busy server (atwInit.c). */
static void
novaDataLimit()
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

    novaDataLimit();
    novaDebug = getenv("NOVA_DEBUG") != NULL;
    if (!novaReg) {
	if (!novaMapCard())
	    FatalError("nova: no Nova/Mach64 found\n");
	ErrorF("nova: Xnova is untested on real hardware (it has only run in Hatari)\n");
    }
    if (!novaMode) {
	for (i = 0; i < NOVA_NMODES; i++)
	    if (novaModes[i].w == novaWantW && novaModes[i].h == novaWantH)
		novaMode = &novaModes[i];
	if (!novaMode)
	    FatalError("nova: no mode %dx%d (-listmodes shows them)\n",
		       novaWantW, novaWantH);
	novaAtwMode.width = novaMode->w;
	novaAtwMode.height = novaMode->h;
	novaAtwMode.bpp = 8;
	atwScreen.mode = &novaAtwMode;
	atwScreen.vt = 0;
	atwScreen.active = 1;
	ErrorF("nova: Mach64 GX, %dx%d at 8 bpp\n", novaMode->w, novaMode->h);
    }

    pScreenInfo->imageByteOrder = IMAGE_BYTE_ORDER;
    pScreenInfo->bitmapScanlineUnit = BITMAP_SCANLINE_UNIT;
    pScreenInfo->bitmapScanlinePad = BITMAP_SCANLINE_PAD;
    pScreenInfo->bitmapBitOrder = BITMAP_BIT_ORDER;
    pScreenInfo->numPixmapFormats = NUMFORMATS;
    for (i = 0; i < NUMFORMATS; i++)
	pScreenInfo->formats[i] = formats[i];

    if (AddScreen(novaScreenInit, argc, argv) < 0)
	FatalError("nova: screen initialisation failed\n");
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
	FatalError("nova: cannot create the input devices\n");
    RegisterPointerDevice(p);
    RegisterKeyboardDevice(k);
    miRegisterPointerDevice(screenInfo.screens[0], p);
    if (!mieqInit(k, p))
	FatalError("nova: cannot initialise the input queue\n");
}

void
OsVendorInit()
{
    novaDataLimit();
}

void
AbortDDX()
{
    novaDisplayOff();
}

void
ddxGiveUp()
{
    novaDisplayOff();
}

/* atwIo.c's -vt switching: Xnova has none (atwScreen.vt is 0) */
void atwVtConsole() { }
void atwVtSwitch(n) int n; { }

/*
 * -mode WxH       640x480, 800x600 or 1024x768 (the default)
 * -copy8, -copy16 write the card a byte or a word at a time (default:
 *                 longwords, which the VME bus splits into words)
 * -listmodes      print the modes and exit
 * -probe          exit 0 if a Nova/Mach64 GX answers, 1 if not (the boot's
 *                 /etc/init.d/atw; it only reads the chip id and tries
 *                 the scratch register)
 */
int
ddxProcessArgument(argc, argv, i)
    int		argc;
    char	**argv;
    int		i;
{
    int j;

    if (strcmp(argv[i], "-mode") == 0 && i + 1 < argc) {
	if (sscanf(argv[i + 1], "%dx%d", &novaWantW, &novaWantH) != 2) {
	    ErrorF("nova: -mode wants WxH, not %s\n", argv[i + 1]);
	    return 0;
	}
	return 2;
    }
    if (strcmp(argv[i], "-copy8") == 0) {
	novaCopyWidth = 1;
	return 1;
    }
    if (strcmp(argv[i], "-copy16") == 0) {
	novaCopyWidth = 2;
	return 1;
    }
    if (strcmp(argv[i], "-probe") == 0) {
	j = novaMapCard();
	ErrorF("nova: %s\n", j ? "Nova/Mach64 GX found" : "no Nova/Mach64");
	exit(j ? 0 : 1);
    }
    if (strcmp(argv[i], "-listmodes") == 0) {
	for (j = 0; j < NOVA_NMODES; j++)
	    ErrorF("  -mode %dx%d  (60 Hz, 8 bpp)\n", novaModes[j].w, novaModes[j].h);
	exit(0);
    }
    return 0;
}

void
ddxUseMsg()
{
    ErrorF("-mode WxH              Nova/Mach64 video mode (default 1024x768)\n");
    ErrorF("-copy8, -copy16        write video memory by bytes or words\n");
    ErrorF("-listmodes             list the modes and exit\n");
    ErrorF("-probe                 exit 0 if the card is there, else 1\n");
}
