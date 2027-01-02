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
#include <sys/wait.h>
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
static volatile unsigned char *novaLin;	/* the linear aperture, when it answers */
static unsigned long novaLinSize = NOVA_LIN_SIZE; /* video memory reachable, bytes */
static unsigned long novaLinMapped;	/* bytes of the aperture mapped at novaLin */
static int	novaMemCode = 0xF3;	/* MEM_CNTL's size: "4 MB", or 0xF2 "2 MB" */
static int	novaMemKB;		/* memory found by the test, 0 = not tested */
static int	novaNoLinear;		/* -nolinear: the paged window only */
static unsigned char *novaShadowFb;	/* what cfb draws */
static unsigned char *novaSent;		/* what the card holds */
static int	novaPage = -1;		/* the 32 KB page at A0000 */
static int	novaCopyWidth = 4;	/* -copy8 / -copy16 */
/* -leave N, bits: what is left as it was before round 7, to tell the
 * changes apart: 1 the FIFO mark at 0, 2 border and cursor as found,
 * 4 memory size 1 MB and the DAC's set-up 0x68, 8 memory clock 40 MHz,
 * 16 row pitch = width, 32 BUS_CNTL / GEN_TEST_CNTL after the mode */
static int novaLeave = 0;
static int novaPitch;			/* bytes from one row to the next on the card */
static int	novaDac;
static int	novaDebug;		/* NOVA_DEBUG set: log every flush */
static ColormapPtr novaInstalledMap;

#define REG(p)	novaReg[p]

/*
 * Modes: VESA DMT / CVT 60 Hz, 8 bits per pixel. A screen must fit in
 * the video memory the card has (novaLinSize: 1, 2 or 4 MB, less the
 * aperture's last 64 KB, which the adapter gives to the I/O ports): up
 * to 1360x768 fits in 1 MB, the ones after it need 2 MB. The 68860
 * takes pixels at up to 135 MHz, which leaves 1600x1200 (162 MHz) and
 * 1920x1080 (138.5 MHz with reduced blanking) out.
 * Horizontal values in multiples of 8 (the CRTC counts characters).
 * Only 640x480, 800x600 and 1024x768 have been seen on a real card.
 */
static struct novaMode {
    int		w, h, khz;
    int		hfp, hsy, hbp, vfp, vsy, vbp;
    int		hpos, vpos;		/* sync polarity: 1 = positive */
} novaModes[] = {
    {  640, 480, 25175, 16,  96,  48, 10, 2, 33, 0, 0 },
    {  800, 600, 40000, 40, 128,  88,  1, 4, 23, 1, 1 },
    { 1024, 768, 65000, 24, 136, 160,  3, 6, 29, 0, 0 },
    { 1280, 720, 74500, 64, 128, 192,  3, 5, 20, 0, 1 },	/* CVT */
    { 1280, 768, 79500, 64, 128, 192,  3, 7, 20, 0, 1 },	/* DMT (CVT) */
    { 1280, 800, 83500, 72, 128, 200,  3, 6, 22, 0, 1 },	/* DMT (CVT) */
    { 1360, 768, 85500, 64, 112, 256,  3, 6, 18, 1, 1 },	/* DMT */
    { 1280, 1024, 108000, 48, 112, 248, 1, 3, 38, 1, 1 },	/* DMT */
    { 1440, 900, 106500, 80, 152, 232,  3, 6, 25, 0, 1 },	/* DMT (CVT) */
    { 1600, 900, 108000, 24,  80,  96,  1, 3, 96, 1, 1 },	/* DMT (reduced blanking) */
    { 1680, 1050, 119000, 48, 32,  80,  3, 6, 21, 1, 0 },	/* DMT (CVT, reduced blanking) */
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
 * The ICS2595 (ATI 18818): a word clocked in on FS3 with the data on FS2
 * (CLOCK_CNTL bits 3 and 2).  In the word: START 0 (bit 0), R/W 0, the
 * location L (0-15 pixel clocks, 16-19 memory clocks), N, EXTFREQ 0, the
 * post divider D, two stop bits.  f = 14.31818 MHz * (N + 257) / 46 / d,
 * d = 8, 4, 2, 1 for D = 0..3.
 *
 * The sequence is the one the card's own TOS driver uses, which is also
 * Linux's (drivers/video/fbdev/aty/mach64_gx.c, aty_set_pll18818): every
 * value is written with STROBE (bit 6) low and the strobe raised by a
 * second write, a 1 bit goes ahead of the word, and the CRTC is in its
 * extended mode meanwhile.  Holding STROBE high through every write (as
 * this did before) left the real card on the clock it had: 640x480 came
 * up, 800x600 and 1024x768 did not.
 */
#define CLK_FS2		0x04
#define CLK_FS3		0x08
#define CLK_STROBE	0x40

static void
novaClkStrobe()
{
    novaDelay();
    REG(M64_CLOCK_CNTL) = REG(M64_CLOCK_CNTL) | CLK_STROBE;
}

static void
novaClkBit(bit)
    int bit;
{
    unsigned char c;

    c = REG(M64_CLOCK_CNTL) & ~(CLK_FS2 | CLK_STROBE);
    REG(M64_CLOCK_CNTL) = bit ? c | CLK_FS2 : c;
    c = REG(M64_CLOCK_CNTL) & ~(CLK_FS3 | CLK_STROBE);
    REG(M64_CLOCK_CNTL) = c;
    novaClkStrobe();
    c = REG(M64_CLOCK_CNTL) & ~CLK_STROBE;
    REG(M64_CLOCK_CNTL) = c | CLK_FS3;
    novaClkStrobe();
}

/* about 15 ms */
static void
novaClkWait()
{
    int i;

    for (i = 0; i < 600; i++)
	novaDelay();
}

static void
novaProgClock(word)
    unsigned long word;
{
    int i;

    novaClkWait();
    REG(M64_CLOCK_CNTL) = 0;
    novaClkStrobe();
    REG(M64_CLOCK_CNTL) = 1;
    novaClkStrobe();
    novaClkBit(1);
    for (i = 0; i < 20; i++) {
	novaClkBit((int)(word & 1));
	word >>= 1;
    }
    novaClkWait();
    (void)REG(M64_DAC_REGS);		/* the DAC's counter back to 0 */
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

/*
 * What the card really does: CRTC_VLINE_CRNT_VLINE's upper half is the
 * line being drawn, so the frames in a stretch of time can be counted
 * and, with the totals just set, the pixel clock worked out.  Frames a
 * thousand seconds, or 0 when the line counter does not move.
 */
#define M64_CRTC_CRNT_VLINE	0x12EE

static int
novaVline()
{
    int h, l;

    do {
	h = REG(M64_CRTC_CRNT_VLINE + 1) & 7;
	l = REG(M64_CRTC_CRNT_VLINE);
    } while (h != (REG(M64_CRTC_CRNT_VLINE + 1) & 7));
    return h << 8 | l;
}

static long
novaFrameRate(ms)
    int ms;
{
    struct timeval t0, t, tf, tl;
    int n = 0, prev, cur;
    long us;

    gettimeofday(&t0, (struct timezone *)0);
    tf = tl = t0;
    prev = novaVline();
    for (;;) {
	cur = novaVline();
	gettimeofday(&t, (struct timezone *)0);
	if (cur < prev) {
	    if (n == 0)
		tf = t;
	    tl = t;
	    n++;
	}
	prev = cur;
	us = (t.tv_sec - t0.tv_sec) * 1000000L + (t.tv_usec - t0.tv_usec);
	if (us < 0 || us > ms * 1000L)
	    break;
    }
    us = (tl.tv_sec - tf.tv_sec) * 1000000L + (tl.tv_usec - tf.tv_usec);
    if (n < 4 || us <= 0)
	return 0;
    return (long)((double)(n - 1) * 1e9 / (double)us);
}

/* the pixel clock in kHz that gives mhz frames a thousand seconds */
static long
novaRateKhz(m, mhz)
    struct novaMode *m;
    long mhz;
{
    double px = (double)(m->w + m->hfp + m->hsy + m->hbp) *
		(double)(m->h + m->vfp + m->vsy + m->vbp);

    return (long)(px * (double)mhz / 1e6 + 0.5);
}

/*
 * After the mode is set: is the pixel clock the one asked for?  If not,
 * the other ways of setting it are tried, then every clock the chip
 * holds, and the nearest is taken.  All of it goes to the log.
 */
static void
novaClockCheck(m)
    struct novaMode *m;
{
    long hz = 0, h;
    int i;

    /* Counting frames from a user process misses some when the process
     * is not running, so a reading is low or right, never high: the
     * highest of three is reported.  Nothing is changed on it (round 6
     * did, on a reading 5% low, and chose a wrong clock). */
    for (i = 0; i < 3; i++)
	if ((h = novaFrameRate(400)) > hz)
	    hz = h;
    if (!hz) {
	ErrorF("nova: the line counter does not move: the frame rate cannot be measured\n");
	return;
    }
    ErrorF("nova: measured %ld.%02ld frames a second: a pixel clock of %ld kHz or more (%d wanted)\n",
	   hz / 1000, hz % 1000 / 10, novaRateKhz(m, hz), m->khz);
}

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

    if (novaLin) {
	/* the linear aperture: video memory as it is, no pages */
	if (novaCopyWidth == 4) {
	    volatile unsigned long *d = (volatile unsigned long *)(novaLin + off);
	    unsigned long *sl = (unsigned long *)src, k = n >> 2;

	    while (k-- > 0)
		*d++ = *sl++;
	} else {
	    volatile unsigned char *d = novaLin + off;

	    while (n-- > 0)
		*d++ = *src++;
	}
	return;
    }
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
 * The linear aperture: is video memory at p? Four bytes are written at
 * eight places across the megabyte and read back; got[] takes the first
 * byte read at each (right: 80 81 .. 87). Returns the bytes that differ.
 * While the card is as it powers up this address holds a copy of ISA's
 * first megabyte, where only the VGA window (place 5) keeps a byte.
 */
static unsigned long novaLinAt[8] = {
    0x00000, 0x10000, 0x20000, 0x40000, 0x80000, 0xA0000, 0xC0000, 0xF0000
};

static int
novaLinearCheck(p, got)
    volatile unsigned char *p;
    unsigned char *got;
{
    int i, bad = 0;

    for (i = 0; i < 8; i++) {
	volatile unsigned char *q = p + novaLinAt[i];

	q[0] = 0x80 + i;
	q[1] = ~(0x80 + i);
	q[2] = 0x55;
	q[3] = 0xAA;
    }
    for (i = 0; i < 8; i++) {
	volatile unsigned char *q = p + novaLinAt[i];

	if (got)
	    got[i] = q[0];
	bad += q[0] != 0x80 + i;
	bad += q[1] != (unsigned char)~(0x80 + i);
	bad += q[2] != 0x55;
	bad += q[3] != 0xAA;
    }
    return bad;
}

/*
 * How much video memory answers. With MEM_CNTL's size at "4 MB", each
 * quarter megabyte of the aperture gets a tag of its own, the highest
 * first, and all are read back: memory that is there holds its tag, an
 * address that only repeats lower memory has had its tag overwritten.
 * (The card's own driver tries 2 MB up and falls back from "4 MB" to
 * "2 MB"; this finds the same and the megabytes as well.)
 * Done by a child that maps one page at each place: one map over all
 * 4 MB is refused, its last 64 KB being the I/O ports' (measured).
 * Sets novaLinSize and novaMemCode; what is found is logged.
 */
#define NOVA_MEM_STEP	0x40000UL
#define NOVA_MEM_NSTEP	16

static void
novaMemSize()
{
    int fd, st = 0, r, n;
    pid_t pid;

    if (novaLeave & 4)
	return;
    pid = fork();
    if (pid == 0) {
	volatile unsigned char *q[NOVA_MEM_NSTEP];
	unsigned char keep[NOVA_MEM_NSTEP][4];
	int i, k;
	caddr_t p;

	fd = open("/dev/mem", O_RDWR);
	if (fd < 0)
	    _exit(0x80);
	for (i = 0; i < NOVA_MEM_NSTEP; i++) {
	    p = mmap((caddr_t)0, 0x1000, PROT_READ | PROT_WRITE, MAP_SHARED,
		     fd, (off_t)(NOVA_LIN_PHYS + i * NOVA_MEM_STEP));
	    if (p == (caddr_t)-1)
		_exit(0x80);
	    q[i] = (volatile unsigned char *)p;
	}
	for (i = 0; i < NOVA_MEM_NSTEP; i++)
	    for (k = 0; k < 4; k++)
		keep[i][k] = q[i][k];
	for (i = NOVA_MEM_NSTEP - 1; i >= 0; i--) {
	    q[i][0] = 0xC0 + i;
	    q[i][1] = ~(0xC0 + i);
	    q[i][2] = 0x5A;
	    q[i][3] = 0xA5 ^ i;
	}
	for (n = 0; n < NOVA_MEM_NSTEP; n++)
	    if (q[n][0] != 0xC0 + n || q[n][1] != (unsigned char)~(0xC0 + n) ||
		q[n][2] != 0x5A || q[n][3] != (unsigned char)(0xA5 ^ n))
		break;
	/* back as it was, the lowest last: that one is real wherever
	 * the others repeat */
	for (i = NOVA_MEM_NSTEP - 1; i >= 0; i--)
	    for (k = 0; k < 4; k++)
		q[i][k] = keep[i][k];
	_exit(0x40 | n);
    }
    if (pid < 0 || waitpid(pid, &st, 0) != pid || !WIFEXITED(st) ||
	!((r = WEXITSTATUS(st)) & 0x40)) {
	ErrorF("nova: video memory: its size could not be tested (status %04x); MEM_CNTL reads %02x; taken as 1 MB\n",
	       st, REG(M64_MEM_CNTL));
	return;
    }
    n = r & 0x3F;
    novaMemKB = n * (int)(NOVA_MEM_STEP >> 10);
    if (n < 16) {
	novaMemCode = 0xF2;
	REG(M64_MEM_CNTL) = 0xF2;
    }
    if (n >= 16)
	novaLinSize = NOVA_LIN_MAX;
    else if (n >= 8)
	novaLinSize = 0x200000UL;
    else
	novaLinSize = NOVA_LIN_SIZE;	/* no card has less */
    ErrorF("nova: video memory: %d KB found (%d of %d quarter megabytes are memory of their own); MEM_CNTL reads %02x\n",
	   novaMemKB, n, NOVA_MEM_NSTEP, REG(M64_MEM_CNTL));
}

/* what the Screen tool (atwconf) and -listmodes go by: the memory the
 * last start found, in KB */
static void
novaMemNote()
{
    FILE *f = fopen(NOVA_MEM_FILE, "w");

    if (!f)
	return;
    fprintf(f, "%lu\n", novaLin ? novaLinSize >> 10 : NOVA_LIN_SIZE >> 10);
    fclose(f);
}

/*
 * Switch the linear aperture on and see whether it is there. The first
 * touch is made by a child process: an address nothing answers at ends
 * that child, not the server. Leaves novaLin set when video memory is
 * there, and the card on the small apertures alone when not.
 */
static void
novaTryLinear()
{
    int fd, st = 0, bad;
    pid_t pid;
    caddr_t p;
    unsigned char got[8];

    novaLin = 0;
    if (novaNoLinear) {
	novaLinSize = NOVA_LIN_SIZE;
	return;
    }
    REG(M64_CONFIG_CNTL) = 0x15;	/* 4 MB aperture at ISA 4 MB, and the small ones */
    REG(M64_CONFIG_CNTL + 1) = 0x00;
    pid = fork();
    if (pid == 0) {
	fd = open("/dev/mem", O_RDWR);
	if (fd < 0)
	    _exit(3);
	p = mmap((caddr_t)0, NOVA_LIN_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED,
		 fd, (off_t)NOVA_LIN_PHYS);
	if (p == (caddr_t)-1)
	    _exit(3);
	_exit(novaLinearCheck((volatile unsigned char *)p, (unsigned char *)0) ? 1 : 0);
    }
    if (pid < 0 || waitpid(pid, &st, 0) != pid || !WIFEXITED(st) || WEXITSTATUS(st) == 3) {
	ErrorF("nova: linear aperture at %lx: the test could not run (status %04x)\n",
	       NOVA_LIN_PHYS, st);
	goto off;
    }
    fd = open("/dev/mem", O_RDWR);
    p = fd < 0 ? (caddr_t)-1 : mmap((caddr_t)0, NOVA_LIN_SIZE, PROT_READ | PROT_WRITE,
				    MAP_SHARED, fd, (off_t)NOVA_LIN_PHYS);
    if (fd >= 0)
	close(fd);
    if (p == (caddr_t)-1) {
	ErrorF("nova: linear aperture at %lx: cannot map it (errno %d)\n", NOVA_LIN_PHYS, errno);
	goto off;
    }
    bad = novaLinearCheck((volatile unsigned char *)p, got);
    ErrorF("nova: linear aperture at %lx: reads %02x %02x %02x %02x %02x %02x %02x %02x (right is 80 81 82 83 84 85 86 87), %d of 32 bytes wrong\n",
	   NOVA_LIN_PHYS, got[0], got[1], got[2], got[3], got[4], got[5], got[6], got[7], bad);
    if (bad == 0) {
	novaLin = (volatile unsigned char *)p;
	novaLinMapped = NOVA_LIN_SIZE;
	ErrorF("nova: drawing through the linear aperture\n");
	novaMemSize();
	if (novaLinSize > NOVA_LIN_SIZE) {
	    /* the rest of it: a new map, the first megabyte's kept
	     * until that is there */
	    fd = open("/dev/mem", O_RDWR);
	    p = fd < 0 ? (caddr_t)-1 : mmap((caddr_t)0, novaLinSize, PROT_READ | PROT_WRITE,
					    MAP_SHARED, fd, (off_t)NOVA_LIN_PHYS);
	    if (fd >= 0)
		close(fd);
	    if (p == (caddr_t)-1) {
		ErrorF("nova: cannot map %lu KB of the aperture (errno %d): staying with 1 MB\n",
		       novaLinSize >> 10, errno);
		novaLinSize = NOVA_LIN_SIZE;
	    } else {
		munmap((caddr_t)novaLin, NOVA_LIN_SIZE);
		novaLin = (volatile unsigned char *)p;
		novaLinMapped = novaLinSize;
	    }
	}
	return;
    }
    munmap(p, NOVA_LIN_SIZE);
off:
    novaLinSize = NOVA_LIN_SIZE;
    REG(M64_CONFIG_CNTL) = 0x04;
    REG(M64_CONFIG_CNTL + 1) = 0x00;
    ErrorF("nova: drawing through the paged window at A0000\n");
}

/*
 * Does video memory take what is written through the window, and give it
 * back? Said in the log at every start: 256 bytes at the start of pages 0
 * and 4 (128 KB further), written and read back a byte, a word and a
 * longword at a time. The screen is redrawn in full afterwards.
 */
static void
novaMemTest()
{
    static char *how[3] = { "bytes", "words", "longwords" };
    int w, i, pg, bad, badodd, first;
    unsigned char want, got;

    for (w = 0; w < 3; w++) {
	bad = badodd = 0;
	first = -1;
	for (pg = 0; pg <= 4; pg += 4) {
	    novaSetPage(pg);
	    for (i = 0; i < 256; i += 1 << w) {
#define PAT(k)	((unsigned char)(((k) * 7 + 0x35 + pg * 16 + w) ^ ((k) & 1 ? 0xA5 : 0)))
		if (w == 0)
		    novaWin[i] = PAT(i);
		else if (w == 1)
		    *(volatile unsigned short *)(novaWin + i) =
			(unsigned short)PAT(i) << 8 | PAT(i + 1);
		else
		    *(volatile unsigned long *)(novaWin + i) =
			(unsigned long)PAT(i) << 24 | (unsigned long)PAT(i + 1) << 16 |
			(unsigned long)PAT(i + 2) << 8 | PAT(i + 3);
	    }
	}
	for (pg = 0; pg <= 4; pg += 4) {
	    novaSetPage(pg);
	    for (i = 0; i < 256; i++) {
		want = PAT(i);
		got = novaWin[i];
		if (got != want) {
		    bad++;
		    if (i & 1)
			badodd++;
		    if (first < 0) {
			first = i;
			ErrorF("nova: memory test, %s: page %d byte %d reads %02x, not %02x\n",
			       how[w], pg, i, got, want);
		    }
		}
	    }
	}
	ErrorF("nova: memory test, written as %s: %d of 512 bytes wrong (%d at odd addresses)\n",
	       how[w], bad, badodd);
    }
    {
	unsigned short a;
	unsigned long b;

	novaSetPage(0);
	for (i = 0; i < 8; i++)
	    novaWin[i] = 0x10 + i;
	a = *(volatile unsigned short *)(novaWin + 2);
	b = *(volatile unsigned long *)(novaWin + 4);
	ErrorF("nova: memory test, 10..17 by bytes read as a word at 2: %04x, a longword at 4: %08lx\n",
	       a, b);
    }
    {
	/* Do the pages select different memory? A byte in each half of
	 * the window for seven pages; a page's upper half is the next
	 * page's lower half, so some are overwritten on purpose. */
	static int pgs[7] = { 0, 1, 2, 3, 4, 8, 16 };
	unsigned char lo[7], hi[7];

	for (i = 0; i < 7; i++) {
	    novaSetPage(pgs[i]);
	    novaWin[0x100] = 0x40 + i;
	    novaWin[0x8100] = 0x60 + i;
	}
	for (i = 0; i < 7; i++) {
	    novaSetPage(pgs[i]);
	    lo[i] = novaWin[0x100];
	    hi[i] = novaWin[0x8100];
	}
	ErrorF("nova: page test, lower half reads %02x %02x %02x %02x %02x %02x %02x (right is 40 41 42 43 44 45 46)\n",
	       lo[0], lo[1], lo[2], lo[3], lo[4], lo[5], lo[6]);
	ErrorF("nova: page test, upper half reads %02x %02x %02x %02x %02x %02x %02x (right is 41 42 43 44 64 65 66)\n",
	       hi[0], hi[1], hi[2], hi[3], hi[4], hi[5], hi[6]);
	ErrorF("nova: CRTC_GEN_CNTL reads %02x %02x %02x %02x (low byte first)\n",
	       REG(M64_CRTC_GEN_CNTL), REG(M64_CRTC_GEN_CNTL + 1),
	       REG(M64_CRTC_GEN_CNTL + 2), REG(M64_CRTC_GEN_CNTL + 3));
    }
#undef PAT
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
	novaCardWrite((unsigned long)y * novaPitch + a * 4, (unsigned char *)(s + a),
		      (unsigned long)(b - a + 1) * 4);
	sent += (long)(b - a + 1) * 4;
    }
    if (novaDebug)
	ErrorF("nova: flush %d,%d-%d,%d: %ld bytes\n", novaDamage.x1, novaDamage.y1,
	       novaDamage.x2, novaDamage.y2, sent);
    novaDamage.x1 = novaDamage.x2 = 0;
}

/* Power-up to accelerator mode at m. */
/* -olddac: the card set up as before 2026-12-19 (no 68860 device set-up,
 * 6-bit palette); -dsra N: the 68860's Device Setup Register A */
static int novaNoVga = 0;		/* -novga: leave the VGA's registers */
/* CRTC_GEN_CNTL's upper bytes. Byte 3: EXT_DISP_EN, CRTC_EN and VGA_LINEAR
 * (bit 27). Without VGA_LINEAR the window at A0000 goes through the VGA's
 * four planes: of every 16 bytes of video memory only 4 can be written,
 * and MEM_VGA_WP_SEL pages nothing (a real card, 2026-12-20: white bars 4
 * pixels wide every 16, pages 0 and 4 the same memory). XFree86's ati
 * driver sets the bit for this aperture; the bit's name and place are in
 * Linux's include/video/mach64.h. -gen3 N / -gen2 N to try others. */
static int novaGen3 = 0x0B, novaGen2 = 0x00;
static int novaOldDac = 0;
static int novaGen2Set = 0;
/* Device Setup Register A of the 68860.  The card's own TOS driver
 * (EMULATOR.PRG 3.03a, read as a specification) writes 0xEC whatever
 * the memory: accelerator pixel port, the port width for more than
 * 1 MB, bit 7 set.  0x68 was written before (1 MB, bit 7 kept). */
static int novaDsra = 0xEC;
static int novaDac8 = 0;		/* 8 bits a primary */

/* The row pitch: the card's driver rounds it up to 128 pixels (896 for
 * 800x600) when the memory allows; where that would not fit (1360x768
 * in 1 MB) it is the width. */
static int
novaPitchFor(m)
    struct novaMode *m;
{
    int p = (novaLeave & 16) ? m->w : (((m->w + 127) >> 3) & ~15) << 3;

    if ((unsigned long)p * m->h > novaLinSize)
	p = m->w;
    return p;
}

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
    /* memory size: the card's driver sets "4 MB" and falls back to 2
     * (novaMemSize, once the linear aperture is there); never 1 */
    REG(M64_MEM_CNTL) = (novaLeave & 4) ? 0xF1 : novaMemCode;
    REG(M64_MEM_CNTL + 1) = 0x01;
    REG(M64_MEM_CNTL + 2) = 0x00;		/* no memory kept back for the VGA
						 * (the real card held 07 here:
						 * a 1 MB boundary, enabled) */
    novaPitch = novaPitchFor(m);
    /* The display FIFO's low-water mark, CRTC_GEN_CNTL bits 16-19: how
     * empty the FIFO between the video memory and the DAC may run
     * before it is refilled.  A PC's BIOS sets it for each mode (Linux
     * keeps what it finds); XFree86 3.3's Mach64 server works it out
     * for the GX as MHz / 6 at 8 bpp with 1 MB, kept within 2 and 6.
     * It was 0 here: enough at 25 MHz, it seems, and not above. */
    if (!novaGen2Set && !(novaLeave & 1)) {
	novaGen2 = m->khz / 6000;
	if (novaGen2 < 2) novaGen2 = 2;
	if (novaGen2 > 6) novaGen2 = 6;
    }
    /* No PC BIOS has run on this card: the border and the hardware
     * cursor registers hold what they woke with (all ones on the real
     * card: a border 255 lines high in colour 255, drawn through the
     * blanking the monitor takes its black level from). */
    if (!(novaLeave & 2)) {
	wr32(M64_OVR_CLR, 0);
	wr32(M64_OVR_WID_LEFT_RIGHT, 0);
	wr32(M64_OVR_WID_TOP_BOTTOM, 0);
	wr32(M64_CUR_OFFSET, 0);
	wr32(M64_CUR_HORZ_VERT_POSN, 0);
	wr32(M64_CUR_HORZ_VERT_OFF, 0);
    }
    ErrorF("nova: FIFO mark %d, border %02x %02x, pitch %d, leave %d\n", novaGen2 & 15,
	   REG(M64_OVR_WID_LEFT_RIGHT), REG(M64_OVR_WID_TOP_BOTTOM), novaPitch, novaLeave);
    REG(M64_CONFIG_CNTL) = 0x04;		/* small apertures, no linear one */
    REG(M64_CONFIG_CNTL + 1) = 0x00;
    REG(M64_DAC_CNTL) = 0x00;
    REG(M64_DAC_CNTL + 1) = 0x20;		/* DAC ports open, 6-bit */
    novaDac = REG(M64_DAC_CNTL + 2) & 7;
    if (novaDac != M64_DAC_ATI68860) {
	ErrorF("nova: DAC type %d; only the ATI-68860 (5) is supported\n", novaDac);
	return FALSE;
    }

    REG(M64_CRTC_GEN_CNTL + 2) = novaGen2;
    REG(M64_CRTC_GEN_CNTL + 3) = novaGen3;	/* accelerator mode */
    novaProgClock(clk);
    /* the memory clock, location 19: the card's driver runs it at
     * 54.8 MHz for 8 bpp and up, 40 MHz (EmuTOS's value) for VGA modes */
    novaProgClock((novaLeave & 8) ? NOVA_MCLK40 : novaClockWord(19, 54800));
    REG(M64_CLOCK_CNTL) = NOVA_VCLK;		/* CLOCK_SEL, divide by 1 */
    novaClkStrobe();
    novaClkWait();
    ErrorF("nova: pixel clock %d kHz, word %05lx, CLOCK_CNTL reads %02x\n",
	   m->khz, clk, REG(M64_CLOCK_CNTL));

    REG(VGA_SETUP) = 0x10;			/* enable the card (EmuTOS) */
    REG(VGA_SETUP_CONTROL) = 0x01;
    REG(VGA_SETUP) = 0x08;
    if (!novaNoVga) {
	/* The window at A0000 is the VGA's: its memory decode is off until
	 * the Misc Output register says so (bit 1; a PC's BIOS or TOS's
	 * driver does this, and the real card read back 08 without), and
	 * bytes go through the sequencer's and the graphics controller's
	 * write path: all planes, chain 4, write mode 0, no masking. */
	static unsigned char seq[5] = { 0x03, 0x01, 0x0F, 0x00, 0x0E };
	static unsigned char gdc[9] = { 0, 0, 0, 0, 0, 0x40, 0x05, 0x0F, 0xFF };
	int i;

	REG(VGA_MISC_W) = 0xE3;
	for (i = 0; i < 5; i++) {
	    REG(VGA_SEQ_I) = i;
	    REG(VGA_SEQ_D) = seq[i];
	}
	for (i = 0; i < 9; i++) {
	    REG(VGA_GDC_I) = i;
	    REG(VGA_GDC_D) = gdc[i];
	}
    }
    REG(VGA_GDC_I) = 6;				/* memory at A0000-AFFFF */
    REG(VGA_GDC_D) = 0x05;

    /* the 68860's registers 8-11 (RS3:RS2 = 2): output 0x1D, graphics
     * mode 0x83 = 8 bpp through the palette, device set-up 0x02 */
    REG(M64_DAC_CNTL) = 0x02;
    REG(M64_DAC_REGS + 2) = 0x1D;
    REG(M64_DAC_REGS + 3) = 0x83;
    REG(M64_DAC_REGS) = 0x02;
    if (!novaOldDac) {
	/* Registers 12-15 (RS3:RS2 = 3): Device Setup Register A takes
	 * the DAC's pixels from the accelerator's port and not the VGA's
	 * (bit 0), with the port width for the video memory fitted (0x04
	 * under 1 MB, 0x08 1 MB, 0x0C more); its bit 7 is kept. A PC's
	 * video BIOS leaves this done; here nothing has. Then DAC_CNTL
	 * and the pixel-width bits of MEM_CNTL. All as Linux's atyfb does
	 * for this DAC on Atari ISA adapters (mach64_gx.c,
	 * aty_set_dac_ATI68860_B; atyfb_set_par). */
	unsigned char t;

	REG(M64_DAC_CNTL) = 0x03;
	t = REG(M64_DAC_REGS);
	if (novaLeave & 4)
	    REG(M64_DAC_REGS) = 0x68 | (t & 0x80);
	else
	    REG(M64_DAC_REGS) = novaDsra;
	REG(M64_DAC_CNTL) = 0x00;
	REG(M64_DAC_CNTL + 1) = 0x21;		/* DAC ports open, 8-bit */
	REG(M64_DAC_CNTL + 2) = 0x05;
	REG(M64_DAC_CNTL + 3) = 0x47;
	novaDac8 = 1;
	t = REG(M64_MEM_CNTL + 3);
	REG(M64_MEM_CNTL + 3) = (t & 0xF0) | 0x02;	/* 8 bpp */
    } else {
	REG(M64_DAC_CNTL) = 0x00;
	novaDac8 = 0;
    }
    REG(M64_DAC_REGS + 2) = 0xFF;		/* pixel mask */

    /* the CRTC: characters of 8 pixels, totals and positions minus one */
    wr32(M64_CRTC_H_TOTAL_DISP, (unsigned long)(hd - 1) << 16 | (ht - 1));
    wr32(M64_CRTC_H_SYNC_STRT_WID, (unsigned long)(hss - 1) |
	 (unsigned long)hsw << 16 | (m->hpos ? 0 : 1UL << 21));
    wr32(M64_CRTC_V_TOTAL_DISP, (unsigned long)(m->h - 1) << 16 | (vt - 1));
    wr32(M64_CRTC_V_SYNC_STRT_WID, (unsigned long)(vss - 1) |
	 (unsigned long)m->vsy << 16 | (m->vpos ? 0 : 1UL << 21));
    wr32(M64_CRTC_OFF_PITCH, (unsigned long)(novaPitch / 8) << 22);
    REG(M64_CRTC_GEN_CNTL) = 0x00;
    REG(M64_CRTC_GEN_CNTL + 1) = 0x02;		/* 8 bpp */
    REG(M64_CRTC_GEN_CNTL + 2) = novaGen2;
    REG(M64_CRTC_GEN_CNTL + 3) = novaGen3;	/* EXT_DISP_EN, CRTC_EN, VGA_LINEAR */
    novaPage = -1;
    if (!(novaLeave & 32)) {
	/* what the card's driver writes after each mode set */
	REG(M64_GEN_TEST_CNTL) = 0x00;
	REG(M64_GEN_TEST_CNTL + 1) = 0x01;
	REG(M64_BUS_CNTL + 2) = 0xAE;
    }
    ErrorF("nova: CRTC_GEN_CNTL reads %02x %02x %02x %02x\n", REG(M64_CRTC_GEN_CNTL),
	   REG(M64_CRTC_GEN_CNTL + 1), REG(M64_CRTC_GEN_CNTL + 2), REG(M64_CRTC_GEN_CNTL + 3));
    novaClockCheck(m);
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
	if (novaDac8) {
	    REG(M64_DAC_REGS + 1) = r >> 8;
	    REG(M64_DAC_REGS + 1) = g >> 8;
	    REG(M64_DAC_REGS + 1) = b >> 8;
	} else {
	    REG(M64_DAC_REGS + 1) = r >> 10;
	    REG(M64_DAC_REGS + 1) = g >> 10;
	    REG(M64_DAC_REGS + 1) = b >> 10;
	}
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

static void novaLendPoll();

/* input, as Xatw takes it (atwIo.c) */
static void
novaBlockHandler(index, blockData, pTimeout, pReadmask)
    int		index;
    pointer	blockData, pTimeout, pReadmask;
{
    novaLendPoll(pTimeout);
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

/*
 * The card brought up in the mode asked for, and the mode that stays.
 * How much memory there is shows only once the card is set up and the
 * aperture is on, so the mode is set first as if all 4 MB were there;
 * when the memory found is too little for it, 1024x768 is set instead,
 * and when only the row pitch was too hopeful, the same mode again.
 */
static struct novaMode *
novaBringUp(m)
    struct novaMode *m;
{
    int i, first;

    novaLinSize = NOVA_LIN_MAX;
    if (!novaSetMode(m))
	return (struct novaMode *)0;
    first = novaPitch;
    novaTryLinear();
    novaMemNote();
    if ((unsigned long)m->w * m->h > novaLinSize) {
	ErrorF("nova: %dx%d needs %lu KB of video memory and %lu KB is there: 1024x768 instead\n",
	       m->w, m->h, ((unsigned long)m->w * m->h + 1023) >> 10, novaLinSize >> 10);
	for (i = 0; i < NOVA_NMODES; i++)
	    if (novaModes[i].w == 1024 && novaModes[i].h == 768)
		m = &novaModes[i];
	first = -1;
    }
    if (first != novaPitchFor(m)) {
	if (!novaSetMode(m))
	    return (struct novaMode *)0;
	if (novaLin) {
	    REG(M64_CONFIG_CNTL) = 0x15;	/* the aperture on again */
	    REG(M64_CONFIG_CNTL + 1) = 0x00;
	}
    }
    return m;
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
	if (!novaLin)
	    novaMemTest();	/* the window at A0000, when that is the path */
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
	ErrorF("nova: Xnova has run on one real Nova/Mach64 card so far; say how it does on yours\n");
    }
    if (!novaMode) {
	for (i = 0; i < NOVA_NMODES; i++)
	    if (novaModes[i].w == novaWantW && novaModes[i].h == novaWantH)
		novaMode = &novaModes[i];
	if (!novaMode)
	    FatalError("nova: no mode %dx%d (-listmodes shows them)\n",
		       novaWantW, novaWantH);
	novaMode = novaBringUp(novaMode);
	if (!novaMode)
	    FatalError("nova: the card could not be set up\n");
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
    /* the system is going down: the picture that says so stays (Xreset) */
    if (access("/etc/opt/sp1/going-down", 0) == 0)
	return;
    novaDisplayOff();
}

/* atwIo.c's -vt switching: Xnova has none (atwScreen.vt is 0) */
void atwVtSwitch(n) int n; { }

/*
 * Ctrl+Alt+F10 lends the keyboard and mouse to the console on the TT's own
 * screen, as Xatw does (../atw/atwVt.c, whose rules these are): Xnova
 * closes /dev/ikbd and the console gets the keys; the card goes on
 * showing X. They come back when the console user logs out, when nobody
 * has logged in there after a minute, or when /tmp/.atwkbd is newer than
 * the loan (atwkbd). The marker is only looked at, never opened.
 */
#define NOVA_KBD_FILE	"/tmp/.atwkbd"
#define NOVA_LEND_WAIT	60
int atwLendAlways = 1;
static int	novaLend;	/* Ctrl+Alt+F10 pressed: lend it at the next block */
static time_t	novaLent;	/* when it was lent, 0 = it is ours */
static int	novaLogin;	/* someone was logged in on the console since */
static int	novaTick;

void
atwVtConsole()
{
    if (!novaLent)
	novaLend = 1;
}

/* someone logged in on the console? (compare devices: utmp names the
 * console by whichever of its device names the login used) */
static int
novaConsoleUser()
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
novaConsoleSay(msg)
    char *msg;
{
    int fd = open("/dev/console", O_WRONLY | O_NOCTTY | O_NDELAY);

    if (fd >= 0) {
	write(fd, msg, strlen(msg));
	close(fd);
    }
}

static void
novaTakeInput(why)
    char *why;
{
    ErrorF("nova: the keyboard back from the console: %s\n", why);
    novaLent = 0;
    atwInputOn();
}

/* from the block handler: lend, or once a second while lent, take back */
static void
novaLendPoll(pTimeout)
    pointer pTimeout;
{
    static struct timeval tv;
    struct timeval **tvp = (struct timeval **)pTimeout;
    struct stat st;
    time_t now;

    if (novaLend) {
	novaLend = 0;
	atwKeysReleaseAll();
	atwInputOff();
	novaLent = time((time_t *)0);
	novaLogin = novaConsoleUser();
	novaTick = 0;
	ErrorF("nova: Ctrl+Alt+F10: the keyboard lent to the console%s\n",
	       novaLogin ? " (someone is logged in there)" : "");
	novaConsoleSay("\r\nThe keyboard is here now (Ctrl+Alt+F10 on the Nova's X screen).\r\n"
		       "Logging out, or atwkbd, gives it back to X; so does a minute without a login.\r\n");
    }
    if (!novaLent)
	return;
    /* (wake every 200 ms while lent: nothing else will) */
    if (tvp && (*tvp == NULL || (*tvp)->tv_sec > 0 || (*tvp)->tv_usec > 200000)) {
	tv.tv_sec = 0;
	tv.tv_usec = 200000;
	*tvp = &tv;
    }
    if (++novaTick < 5)
	return;
    novaTick = 0;
    now = time((time_t *)0);
    if (stat(NOVA_KBD_FILE, &st) == 0 && st.st_mtime >= novaLent)
	novaTakeInput("atwkbd");
    else if (novaConsoleUser())
	novaLogin = 1;
    else if (novaLogin)
	novaTakeInput("logged out");
    else if (now - novaLent >= NOVA_LEND_WAIT)
	novaTakeInput("no login within a minute");
}

/*
 * -mode WxH       640x480, 800x600, 1024x768 (the default), or wide:
 *                 1280x720, 1280x768, 1280x800, 1360x768; with more
 *                 than 1 MB of video memory also 1280x1024, 1440x900,
 *                 1600x900, 1680x1050
 * -copy8, -copy16 write the card a byte or a word at a time (default:
 *                 longwords, which the VME bus splits into words)
 * -dsra N         the ATI-68860's Device Setup Register A (default 0x68:
 *                 0x60 + 0x08 for 1 MB of video memory; 0x64 less, 0x6C more)
 * -olddac         do not write it, nor DAC_CNTL's upper half and MEM_CNTL's
 *                 pixel width, and load the palette with 6 bits a primary
 * -novga          do not set up the VGA's memory path (Misc Output,
 *                 sequencer, graphics controller) for the window at A0000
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
    if (strcmp(argv[i], "-nolinear") == 0) {
	novaNoLinear = 1;
	return 1;
    }
    if (strcmp(argv[i], "-novga") == 0) {
	novaNoVga = 1;
	return 1;
    }
    if (strcmp(argv[i], "-gen3") == 0 && i + 1 < argc) {
	novaGen3 = (int)strtol(argv[i + 1], (char **)0, 0) & 0xFF;
	return 2;
    }
    if (strcmp(argv[i], "-gen2") == 0 && i + 1 < argc) {
	novaGen2 = (int)strtol(argv[i + 1], (char **)0, 0) & 0xFF;
	novaGen2Set = 1;
	return 2;
    }
    if (strcmp(argv[i], "-leave") == 0 && i + 1 < argc) {
	novaLeave = atoi(argv[i + 1]);
	return 2;
    }
    if (strcmp(argv[i], "-olddac") == 0) {
	novaOldDac = 1;
	return 1;
    }
    if (strcmp(argv[i], "-dsra") == 0 && i + 1 < argc) {
	novaDsra = (int)strtol(argv[i + 1], (char **)0, 0);
	return 2;
    }
    if (strcmp(argv[i], "-probe") == 0) {
	j = novaMapCard();
	ErrorF("nova: %s\n", j ? "Nova/Mach64 GX found" : "no Nova/Mach64");
	exit(j ? 0 : 1);
    }
    if (strcmp(argv[i], "-listmodes") == 0) {
	/* the modes that fit the memory the last start found (all of
	 * them before the first start: one too big falls back) */
	{
	    unsigned long kb = 4096;
	    FILE *f = fopen(NOVA_MEM_FILE, "r");

	    if (f) {
		if (fscanf(f, "%lu", &kb) != 1 || kb < 1024)
		    kb = 4096;
		fclose(f);
	    }
	    for (j = 0; j < NOVA_NMODES; j++)
		if ((unsigned long)novaModes[j].w * novaModes[j].h <= kb << 10)
		    ErrorF("  -mode %dx%d  (60 Hz, 8 bpp)\n", novaModes[j].w, novaModes[j].h);
	}
	exit(0);
    }
    return 0;
}

void
ddxUseMsg()
{
    ErrorF("-mode WxH              Nova/Mach64 video mode (default 1024x768)\n");
    ErrorF("-copy8, -copy16        write video memory by bytes or words\n");
    ErrorF("-dsra N                the DAC's Device Setup Register A (default 0xEC)\n");
    ErrorF("-nolinear              draw through the paged window at A0000 only\n");
    ErrorF("-gen3 N / -gen2 N      CRTC_GEN_CNTL's bytes 3 and 2 (default 0x0B and 0)\n");
    ErrorF("-novga                 leave the VGA registers that open the memory window\n");
    ErrorF("-olddac                leave the DAC's device set-up alone, 6-bit palette\n");
    ErrorF("-listmodes             list the modes and exit\n");
    ErrorF("-probe                 exit 0 if the card is there, else 1\n");
}
