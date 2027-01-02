/*
 * nova.h - X11R6.3 ddx for the Nova graphics card with an ATI Mach64 GX
 * (ATI-68860 DAC, ICS2595/ATI18818 clock chip) in a TT, under Atari
 * System V.
 *
 * Where the card is (measured on a real Nova/Mach64, 2026-12, see
 * tools/novaprobe): its ISA I/O ports at 0xFE900000 + port, its first
 * 1 MB of ISA memory at 0xFE800000 (repeated through the rest of the
 * adapter's A24 range while the card is as it powers up). With the
 * linear aperture switched on at ISA 4 MB (CONFIG_CNTL 0x15), video
 * memory is one plain run of bytes at 0xFEC00000: this is what the
 * card's own TOS driver uses, and what Xnova draws through. Should that
 * not answer, the screen is written through the two 32 KB "small
 * apertures" at ISA A0000-AFFFF, paged by MEM_VGA_WP_SEL (on the one
 * real card tried, 2026-12-20, those went through the VGA's planes and
 * did not page).
 *
 * A 68000 byte at an even or odd address is the ISA byte at that
 * address; a word puts its high byte at the even address (EmuTOS's
 * bios/nova.c relies on this). Until BUS_CNTL asks for 16-bit cycles
 * the card answers reads at odd addresses with 0xFF (measured).
 *
 * The keyboard and mouse code is Xatw's (../atw/atwIo.c, atwKMap.c),
 * which expects atwScreen: Xnova keeps one with vt 0, always active.
 */
#ifndef NOVA_H
#define NOVA_H

#define NOVA_REG_PHYS	0xFE900000UL	/* ISA I/O space */
#define NOVA_REG_SIZE	0x00010000UL
#define NOVA_WIN_PHYS	0xFE8A0000UL	/* ISA A0000: the two small apertures */
#define NOVA_WIN_SIZE	0x00010000UL
#define NOVA_LIN_PHYS	0xFEC00000UL	/* the linear aperture (ISA 4 MB) */
#define NOVA_LIN_SIZE	0x00100000UL	/* 1 MB of it: what every card has */
#define NOVA_LIN_MAX	0x003F0000UL	/* 4 MB less the last 64 KB: the adapter
					 * puts the I/O ports (A16) there */
#define NOVA_MEM_FILE	"/var/opt/sp1/novamem"	/* KB of video memory, from the last start */

/* Mach64 registers, byte addresses in the sparse I/O map */
#define M64_CRTC_H_TOTAL_DISP	0x02EC
#define M64_CRTC_H_SYNC_STRT_WID 0x06EC
#define M64_CRTC_V_TOTAL_DISP	0x0AEC
#define M64_CRTC_V_SYNC_STRT_WID 0x0EEC
#define M64_CRTC_OFF_PITCH	0x16EC
#define M64_CRTC_INT_CNTL	0x1AEC
#define M64_CRTC_GEN_CNTL	0x1EEC
#define M64_SCRATCH_REG1	0x46EC
#define M64_CLOCK_CNTL		0x4AEC
#define M64_BUS_CNTL		0x4EEC
#define M64_MEM_CNTL		0x52EC
#define M64_MEM_VGA_WP_SEL	0x56EC
#define M64_MEM_VGA_RP_SEL	0x5AEC
#define M64_DAC_REGS		0x5EEC
#define M64_DAC_CNTL		0x62EC
#define M64_OVR_CLR		0x22EC
#define M64_OVR_WID_LEFT_RIGHT	0x26EC
#define M64_OVR_WID_TOP_BOTTOM	0x2AEC
#define M64_CUR_OFFSET		0x36EC
#define M64_CUR_HORZ_VERT_POSN	0x3AEC
#define M64_CUR_HORZ_VERT_OFF	0x3EEC
#define M64_GEN_TEST_CNTL	0x66EC
#define M64_CONFIG_CNTL		0x6AEC
#define M64_CONFIG_CHIP_ID	0x6EEC
#define M64_GX_CHIP_ID		0xD7
#define M64_DAC_ATI68860	5

#define VGA_MISC_W		0x03C2
#define VGA_SEQ_I		0x03C4
#define VGA_SEQ_D		0x03C5
#define VGA_GDC_I		0x03CE
#define VGA_GDC_D		0x03CF
#define VGA_SETUP		0x46E8		/* ROM_PAGE_SEL in EmuTOS */
#define VGA_SETUP_CONTROL	0x0102

extern BoxRec	novaDamage;
extern void	novaDamageBox();
extern Bool	novaShadowInit();

#endif
