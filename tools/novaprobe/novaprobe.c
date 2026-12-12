/*
 * novaprobe.c: what a Nova graphics card on the VME bus shows, for writing
 * its Unix driver without the card at hand.  A TOS program (TT, Mega STE):
 * it only READS from the card - no register is written, so the card and
 * whatever TOS driver set it up are left exactly as they were - and writes
 *
 *   NOVAPROB.TXT  which of the Nova addresses EmuTOS knows answer; for an
 *                 ATI Mach64 its configuration, CRTC, memory, DAC and clock
 *                 registers; the VGA registers that read without an index
 *   NOVAROM.BIN   the card's video BIOS ROM (64 KB at memory base + 0xC0000)
 *
 * next to itself (the current directory).  Every read goes through a bus
 * error handler, so an address with nothing behind it is reported, not a
 * crash.  The addresses come from EmuTOS's bios/nova.c (no code taken).
 *
 * Build: m68k-atari-mint-gcc -O2 -o NOVAPROB.TOS novaprobe.c
 * Copyright 2026 Slaapliedje.  GNU General Public License version 2.
 */
#include <stdio.h>
#include <string.h>
#include <osbind.h>
#include <mint/cookie.h>

/* safe_rb(addr): the byte there, or -1 on a bus error.  Supervisor mode,
   with be_handler installed as the bus error vector. */
long be_sp;
long safe_rb(volatile unsigned char *a);
void be_handler(void);
__asm__(
"	.text\n"
"	.globl	_safe_rb\n"
"_safe_rb:\n"
"	move.l	4(%sp),%a0\n"
"	move.l	%sp,_be_sp\n"
"	moveq	#0,%d0\n"
"	move.b	(%a0),%d0\n"
"	nop\n"
"	rts\n"
"	.globl	_be_handler\n"
"_be_handler:\n"
"	move.l	_be_sp,%sp\n"
"	moveq	#-1,%d0\n"
"	rts\n");

static FILE *out;

struct base { const char *what; unsigned long reg, mem; };
static const struct base bases[] = {
	{ "Nova/Mach32 or Mach64 in a TT (EmuTOS)", 0xFE900000UL, 0xFE800000UL },
	{ "Nova/ET4000 in a TT or Mega STE", 0xFEDC0000UL, 0xFEC00000UL },
	{ "CrazyDots in a TT or Mega STE", 0xFEBF0000UL, 0xFEC00000UL },
};

/* Mach64 registers in ISA I/O space: 32 bits at port, port+1..+3 (low byte first) */
struct reg { const char *name; unsigned port; };
static const struct reg m64[] = {
	{ "CRTC_H_TOTAL_DISP", 0x02EC }, { "CRTC_H_SYNC_STRT_WID", 0x06EC },
	{ "CRTC_V_TOTAL_DISP", 0x0AEC }, { "CRTC_V_SYNC_STRT_WID", 0x0EEC },
	{ "CRTC_OFF_PITCH", 0x16EC }, { "CRTC_INT_CNTL", 0x1AEC },
	{ "CRTC_GEN_CNTL", 0x1EEC }, { "OVR_CLR", 0x22EC }, { "OVR_WID_LEFT_RIGHT", 0x26EC },
	{ "OVR_WID_TOP_BOTTOM", 0x2AEC }, { "CUR_CLR0", 0x2EEC }, { "CUR_CLR1", 0x32EC },
	{ "CUR_OFFSET", 0x36EC }, { "CUR_HORZ_VERT_POSN", 0x3AEC },
	{ "CUR_HORZ_VERT_OFF", 0x3EEC }, { "SCRATCH_REG0", 0x42EC }, { "SCRATCH_REG1", 0x46EC },
	{ "CLOCK_CNTL", 0x4AEC }, { "BUS_CNTL", 0x4EEC }, { "MEM_CNTL", 0x52EC },
	{ "MEM_VGA_WP_SEL", 0x56EC }, { "MEM_VGA_RP_SEL", 0x5AEC }, { "DAC_CNTL", 0x62EC },
	{ "GEN_TEST_CNTL", 0x66EC }, { "CONFIG_CNTL", 0x6AEC }, { "CONFIG_CHIP_ID", 0x6EEC },
	{ "CONFIG_STAT0", 0x72EC }, { "CONFIG_STAT1", 0x76EC },
};

/* VGA registers that read without writing an index first (and without
   side effects: not 0x3DA, which resets the attribute flip-flop, nor the
   DAC data port) */
static const struct reg vga[] = {
	{ "VIDSUB (3C3)", 0x3C3 }, { "SEQ index (3C4)", 0x3C4 }, { "DAC mask (3C6)", 0x3C6 },
	{ "DAC state (3C7)", 0x3C7 }, { "DAC write index (3C8)", 0x3C8 },
	{ "Feature control (3CA)", 0x3CA }, { "Misc output (3CC)", 0x3CC },
	{ "GDC index (3CE)", 0x3CE }, { "CRTC index (3D4)", 0x3D4 },
	{ "CRTC index mono (3B4)", 0x3B4 },
};

static void hexline(unsigned long a, const unsigned char *b, const short *ok, int n)
{
	int i;
	fprintf(out, "  %08lx:", a);
	for (i = 0; i < n; i++)
		if (ok[i]) fprintf(out, " %02x", b[i]); else fprintf(out, " --");
	fprintf(out, "  ");
	for (i = 0; i < n; i++)
		fputc(ok[i] && b[i] >= 32 && b[i] < 127 ? b[i] : '.', out);
	fputc('\n', out);
}

static long probe(void)
{
	void *old = (void *)Setexc(2, (void (*)(void))be_handler);
	unsigned i, j;
	long found = -1;
	long cookie;

	fprintf(out, "novaprobe: Nova graphics card probe (read-only)\n");
	if (Getcookie(C__MCH, &cookie) == C_FOUND)
		fprintf(out, "_MCH cookie: %08lx (0x00020000 TT, 0x00010010 Mega STE)\n", cookie);
	else
		fprintf(out, "_MCH cookie: none\n");
	if (Getcookie(C__VDO, &cookie) == C_FOUND)
		fprintf(out, "_VDO cookie: %08lx\n", cookie);
	if (Getcookie(0x4E4F5641L /* NOVA */, &cookie) == C_FOUND)
		fprintf(out, "NOVA cookie: %08lx (a Nova TOS driver is loaded)\n", cookie);
	else
		fprintf(out, "NOVA cookie: none (no Nova TOS driver loaded, or it sets no cookie)\n");
	fprintf(out, "\nAddresses (register base + VIDSUB 0x3C3, memory base, memory base + 0x80000):\n");
	for (i = 0; i < sizeof bases / sizeof bases[0]; i++) {
		long r = safe_rb((volatile unsigned char *)(bases[i].reg + 0x3C3));
		long m = safe_rb((volatile unsigned char *)bases[i].mem);
		long m2 = safe_rb((volatile unsigned char *)(bases[i].mem + 0x80000UL));
		fprintf(out, "  %-42s reg %08lx: %s  mem %08lx: %s  +80000: %s\n", bases[i].what,
			bases[i].reg, r < 0 ? "bus error" : "answers",
			bases[i].mem, m < 0 ? "bus error" : "answers", m2 < 0 ? "bus error" : "answers");
		if (r >= 0 && found < 0)
			found = i;
	}

	for (i = 0; i < sizeof bases / sizeof bases[0]; i++) {
		unsigned long rb = bases[i].reg;
		if (safe_rb((volatile unsigned char *)(rb + 0x3C3)) < 0)
			continue;
		fprintf(out, "\n== %s, registers at %08lx\n", bases[i].what, rb);
		fprintf(out, "VGA registers that read without an index:\n");
		for (j = 0; j < sizeof vga / sizeof vga[0]; j++) {
			long v = safe_rb((volatile unsigned char *)(rb + vga[j].port));
			if (v < 0) fprintf(out, "  %-24s bus error\n", vga[j].name);
			else fprintf(out, "  %-24s %02lx\n", vga[j].name, v);
		}
		fprintf(out, "Mach64 registers (32 bits, bytes port+0..+3; the value low byte first):\n");
		for (j = 0; j < sizeof m64 / sizeof m64[0]; j++) {
			long b[4]; int k, bad = 0;
			for (k = 0; k < 4; k++) {
				b[k] = safe_rb((volatile unsigned char *)(rb + m64[j].port + k));
				bad |= b[k] < 0;
			}
			if (bad) {
				fprintf(out, "  %-22s %04x: bus error (%ld %ld %ld %ld)\n", m64[j].name, m64[j].port,
					b[0], b[1], b[2], b[3]);
				continue;
			}
			fprintf(out, "  %-22s %04x: %02lx %02lx %02lx %02lx = %08lx\n", m64[j].name, m64[j].port,
				b[0], b[1], b[2], b[3],
				(unsigned long)b[0] | (unsigned long)b[1] << 8 | (unsigned long)b[2] << 16 |
				(unsigned long)b[3] << 24);
		}
		fprintf(out, "  (Mach64 GX: CONFIG_CHIP_ID low byte d7)\n");
		fprintf(out, "Mach32 scratch/config (bytes): CONFIG_STATUS_1 12EE %02lx %02lx, SCRATCH_PAD_1 56EE %02lx %02lx,"
			" MEM_CFG 5EEE %02lx %02lx\n",
			safe_rb((volatile unsigned char *)(rb + 0x12EE)), safe_rb((volatile unsigned char *)(rb + 0x12EF)),
			safe_rb((volatile unsigned char *)(rb + 0x56EE)), safe_rb((volatile unsigned char *)(rb + 0x56EF)),
			safe_rb((volatile unsigned char *)(rb + 0x5EEE)), safe_rb((volatile unsigned char *)(rb + 0x5EEF)));
	}

	if (found >= 0) {
		unsigned long rom = bases[found].mem + 0xC0000UL, a;
		static unsigned char buf[65536];
		static short ok[65536];
		long bad = 0;
		FILE *f;
		for (a = 0; a < 65536UL; a++) {
			long v = safe_rb((volatile unsigned char *)(rom + a));
			ok[a] = v >= 0;
			buf[a] = v < 0 ? 0xFF : (unsigned char)v;
			bad += v < 0;
		}
		fprintf(out, "\nVideo BIOS ROM at %08lx (64 KB, %ld bytes gave a bus error):\n", rom, bad);
		for (a = 0; a < 0x100; a += 16)
			hexline(rom + a, buf + a, ok + a, 16);
		fprintf(out, "  ROM signature 55 AA: %s; ATI magic \"761295520\" at +0x31: %s\n",
			buf[0] == 0x55 && buf[1] == 0xAA ? "yes" : "no",
			memcmp(buf + 0x31, "761295520", 9) == 0 ? "yes" : "no");
		if ((f = fopen("NOVAROM.BIN", "wb")) != NULL) {
			fwrite(buf, 1, sizeof buf, f);
			fclose(f);
			fprintf(out, "  written to NOVAROM.BIN\n");
		}
	} else {
		fprintf(out, "\nNo Nova register base answered: nothing more to read.\n");
	}
	Setexc(2, (void (*)(void))old);
	return 0;
}

int main(void)
{
	out = fopen("NOVAPROB.TXT", "w");
	if (out == NULL) {
		Cconws("novaprobe: cannot create NOVAPROB.TXT\r\n");
		return 1;
	}
	Supexec(probe);
	fclose(out);
	Cconws("novaprobe: NOVAPROB.TXT written (and NOVAROM.BIN when a card answered).\r\n"
	       "Press a key.\r\n");
	Cconin();
	return 0;
}
