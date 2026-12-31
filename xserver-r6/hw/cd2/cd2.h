/*
 * cd2.h - X11R6.3 ddx for the TKR Crazy Dots II, a Tseng ET4000 VME
 * graphics card in a TT, under Atari System V.
 *
 * Where the card is (as NetBSD's et at vme takes it, sys/arch/atari/vme/
 * et4000.c, and LEMU's -M ataritt,vme-video=crazydots2): the ET4000's
 * ISA I/O ports at VME A24 0xBF0000 (0xFEBF03C0 is port 3C0h), its video
 * memory at 0xC00000 (0xFEC00000), 1 MB, or 2 MB with LEMU's
 * vme-video-mb=2. With CRTC 36h bit 4 (linear map) all of the memory is
 * one plain run of bytes from there, a byte a pixel in chain 4 mode.
 *
 * The card has no BIOS: Xcd2 sets every VGA register for its mode. The
 * ET4000 has no hardware cursor; mi's software cursor draws it.
 *
 * The keyboard and mouse code is Xatw's (../atw/atwIo.c, atwKMap.c),
 * which expects atwScreen: Xcd2 keeps one with vt 0, always active.
 */
#ifndef CD2_H
#define CD2_H

#define CD2_REG_PHYS	0xFEBF0000UL	/* ISA I/O space */
#define CD2_REG_SIZE	0x00010000UL
#define CD2_MEM_PHYS	0xFEC00000UL	/* video memory, linear */
#define CD2_MEM_MAX	0x00200000UL	/* 2 MB at most */

/* VGA ports, colour addressing (Misc Output bit 0 set) */
#define VGA_ATC		0x3C0
#define VGA_ATC_R	0x3C1
#define VGA_MISC_W	0x3C2
#define VGA_SEQ_I	0x3C4
#define VGA_SEQ_D	0x3C5
#define VGA_DAC_MASK	0x3C6
#define VGA_DAC_RI	0x3C7
#define VGA_DAC_WI	0x3C8
#define VGA_DAC_D	0x3C9
#define VGA_MISC_R	0x3CC
#define VGA_GDC_I	0x3CE
#define VGA_GDC_D	0x3CF
#define VGA_CRTC_I	0x3D4
#define VGA_CRTC_D	0x3D5
#define VGA_STAT	0x3DA

/* ET4000 */
#define ET_KEY1		0x3BF		/* 03h, then A0h to 3D8h: the KEY */
#define ET_KEY2		0x3D8
#define ET_SEGHI	0x3CB		/* segment bits 5-4 (W32, 2 MB) */
#define ET_SEG		0x3CD		/* 64K segments */
#define ET_CR_START	0x33		/* start address bits 17-16 */
#define ET_CR_COMPAT	0x34		/* bit 1: clock select 2 */
#define ET_CR_OVFHI	0x35		/* vertical bit 10s, interlace */
#define ET_CR_VSCFG1	0x36		/* bit 4: linear map */
#define ET_CR_HOVF	0x3F		/* horizontal bit 8s, offset bit 8 */
#define ET_SR_AUX	0x07		/* TS auxiliary mode */
#define ET_ATC_MISC	0x16

#define CD2_LINEAR	0x10

#endif
