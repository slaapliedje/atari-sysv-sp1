/*
 * m64test.c: draw on a Nova/Mach64 in the Mach64's accelerator mode, the
 * way an X server for it would, to test Hatari's Mach64 emulation (and,
 * one day, a real card).  A TOS program for the TT.  It WRITES to the
 * card: run it only on a Nova/Mach64.
 *
 * 640x480 at 8 bpp (colour bars through the palette), then 16 bpp
 * (RGB565 gradients), then 32 bpp, each for about 8 s; video memory is
 * reached through the two 32 KB small apertures at A0000/A8000
 * (MEM_VGA_WP_SEL), one byte at a time in the card's little-endian
 * order.  Leaves the card in VGA mode again at the end.
 *
 * Build: m68k-atari-mint-gcc -O2 -o M64TEST.PRG m64test.c
 * Copyright 2026 Slaapliedje.  GNU General Public License version 2.
 */
#include <osbind.h>

#define REGB	((volatile unsigned char *)0xFE900000UL)	/* ISA I/O */
#define MEMB	((volatile unsigned char *)0xFE800000UL)	/* ISA memory */

/* the sparse I/O addresses of the Mach64 registers */
#define CRTC_H_TOTAL_DISP	0x02EC
#define CRTC_V_TOTAL_DISP	0x0AEC
#define CRTC_OFF_PITCH		0x16EC
#define CRTC_GEN_CNTL		0x1EEC
#define MEM_VGA_WP_SEL		0x56EC
#define MEM_VGA_RP_SEL		0x5AEC
#define DAC_REGS		0x5EEC
#define DAC_CNTL		0x62EC
#define CONFIG_CNTL		0x6AEC

static void wr32(unsigned port, unsigned long v)
{
	REGB[port] = v; REGB[port + 1] = v >> 8;
	REGB[port + 2] = v >> 16; REGB[port + 3] = v >> 24;
}

static unsigned long rd32(unsigned port)
{
	return REGB[port] | (unsigned long)REGB[port + 1] << 8 |
	       (unsigned long)REGB[port + 2] << 16 | (unsigned long)REGB[port + 3] << 24;
}

static unsigned long curpage = 0xFFFFFFFFUL;

/* byte A of video memory, through the A0000 page */
static void vput(unsigned long a, unsigned char v)
{
	unsigned long page = a >> 15;
	if (page != curpage) {
		REGB[MEM_VGA_WP_SEL] = page;		/* A0000-A7FFF */
		REGB[MEM_VGA_WP_SEL + 2] = page + 1;	/* A8000-AFFFF */
		REGB[MEM_VGA_RP_SEL] = page;
		REGB[MEM_VGA_RP_SEL + 2] = page + 1;
		curpage = page;
	}
	MEMB[0xA0000UL + (a & 0x7FFF)] = v;
}

static unsigned char vget(unsigned long a)
{
	if ((a >> 15) != curpage) {
		curpage = a >> 15;
		REGB[MEM_VGA_WP_SEL] = curpage; REGB[MEM_VGA_WP_SEL + 2] = curpage + 1;
		REGB[MEM_VGA_RP_SEL] = curpage; REGB[MEM_VGA_RP_SEL + 2] = curpage + 1;
	}
	return MEMB[0xA0000UL + (a & 0x7FFF)];
}

static void mode(int pixwidth)
{
	unsigned long gen = rd32(CRTC_GEN_CNTL);
	wr32(CRTC_H_TOTAL_DISP, (79UL << 16) | 99);	/* 640 shown, 800 total */
	wr32(CRTC_V_TOTAL_DISP, (479UL << 16) | 524);	/* 480 shown, 525 total */
	wr32(CRTC_OFF_PITCH, 80UL << 22);		/* start 0, 640 pixels a line */
	gen = (gen & ~(7UL << 8) & ~(1UL << 6)) | ((unsigned long)pixwidth << 8) | (3UL << 24);
	wr32(CRTC_GEN_CNTL, gen);
}

static void wait(int vbls)
{
	while (vbls-- > 0)
		Vsync();
}

static unsigned long result;

static long run(void)
{
	unsigned x, y, i;
	unsigned long a;

	REGB[CONFIG_CNTL] |= 4;			/* small apertures on */

	/* 8 bpp: a palette of 16 hues x 16 shades, bars of it */
	REGB[DAC_CNTL + 1] &= ~1;		/* 6-bit DAC */
	REGB[DAC_CNTL] &= ~3;			/* RS3:2 = 0: the palette */
	REGB[DAC_REGS + 2] = 0xFF;		/* mask */
	REGB[DAC_REGS] = 0;			/* write index */
	for (i = 0; i < 256; i++) {
		unsigned h = i >> 4, s = i & 15;
		REGB[DAC_REGS + 1] = (h & 1 ? 63 : 0) * s / 15 + (h & 8 ? 20 : 0) * (15 - s) / 15;
		REGB[DAC_REGS + 1] = (h & 2 ? 63 : 0) * s / 15;
		REGB[DAC_REGS + 1] = (h & 4 ? 63 : 0) * s / 15;
	}
	mode(2);
	for (y = 0; y < 480; y++)
		for (x = 0; x < 640; x++)
			vput((unsigned long)y * 640 + x, (unsigned char)(((y / 30) << 4) | (x / 40)));
	/* read back two pixels through the read page */
	result = (unsigned long)vget(0) << 24 | (unsigned long)vget(479UL * 640 + 639) << 16;
	wait(400);

	/* 16 bpp: red across, green down, blue in the corner squares */
	mode(4);
	for (y = 0; y < 480; y++)
		for (x = 0; x < 640; x++) {
			unsigned r = x * 31 / 639, g = y * 63 / 479, b = ((x / 80 + y / 80) & 1) ? 31 : 0;
			unsigned p = (r << 11) | (g << 5) | b;
			a = ((unsigned long)y * 640 + x) * 2;
			vput(a, p);			/* low byte first */
			vput(a + 1, p >> 8);
		}
	wait(400);

	/* 32 bpp: B, G, R, x */
	mode(6);
	for (y = 0; y < 480; y++)
		for (x = 0; x < 640; x++) {
			a = ((unsigned long)y * 640 + x) * 4;
			vput(a, (x + y) & 255);		/* blue */
			vput(a + 1, y * 255 / 479);	/* green */
			vput(a + 2, x * 255 / 639);	/* red */
			vput(a + 3, 0);
		}
	wait(400);

	/* back to VGA mode */
	wr32(CRTC_GEN_CNTL, (rd32(CRTC_GEN_CNTL) & ~(1UL << 24)));
	REGB[CONFIG_CNTL] &= ~4;
	return 0;
}

int main(void)
{
	char msg[40];
	int i;
	static const char hex[] = "0123456789ABCDEF";

	Supexec(run);
	for (i = 0; i < 8; i++)
		msg[i] = hex[(result >> (28 - 4 * i)) & 15];
	msg[8] = 0;
	Cconws("m64test: read back ");
	Cconws(msg);
	Cconws(" (expect 00FF0000: the first pixel 00, the last FF)\r\n");
	return 0;
}
