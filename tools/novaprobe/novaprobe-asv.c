/*
 * novaprobe-asv.c: the Nova probe (novaprobe.c) as an Atari System V
 * program, for a TT reached by telnet.  Without an argument it is
 * read-only: nothing on the card is written.  Each 4 KB page is mapped through /dev/mem, which refuses
 * (ENXIO) a page that would bus-error, and is first read in a child
 * process (as tools/atw/atwprobe.c does), so a bus error there kills only
 * the child: an address with nothing behind it is reported, not a crash.
 *
 *   novaprobe > novaprobe.txt      the report on standard output
 *                                  (NOVAROM.BIN: the card's video BIOS,
 *                                  64 KB, in the current directory)
 *
 *   novaprobe mem                  how much video memory a Mach64 has: this
 *                                  one WRITES (four bytes in 16 places of
 *                                  video memory, and two registers), and
 *                                  puts everything back as it was
 *
 * Under ASV the Nova's TOS driver has not run (the TT boots System V
 * before the AUTO folder), so this shows the card as it comes out of
 * power-up; NOVAPROB.TOS under TOS shows it as that driver left it.
 *
 * Build: ASV_SYSROOT=... ../../rsync/asv-static-cc -O -o novaprobe novaprobe-asv.c
 * Copyright 2026 Slaapliedje.  GNU General Public License version 2.
 */
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/mman.h>
#include <sys/wait.h>

static int memfd;

/* can page pg be read? tried in a child, which a bus error kills */
static int page_ok(unsigned long pg)
{
	int st;
	pid_t pid = fork();
	if (pid == 0) {
		volatile unsigned char *p = (volatile unsigned char *)
			mmap((caddr_t)0, 0x1000, PROT_READ, MAP_SHARED, memfd, (off_t)pg);
		volatile unsigned char x;
		int i;
		if (p == (volatile unsigned char *)-1)
			_exit(1);
		for (i = 0; i < 0x1000; i += 0x100)
			x = p[i];
		_exit(0);
	}
	if (pid < 0 || waitpid(pid, &st, 0) < 0)
		return 0;
	return st == 0;
}

/* the byte at physical address pa, or -1 (nothing there) */
static long rb(unsigned long pa)
{
	static unsigned long mapped_pg = 1;		/* not page-aligned: none yet */
	static volatile unsigned char *mp;
	static int bad;
	unsigned long pg = pa & ~0xFFFUL;
	volatile long v;

	if (pg != mapped_pg) {
		if (mp != NULL && !bad)
			munmap((caddr_t)mp, 0x1000);
		mapped_pg = pg;
		mp = NULL;
		bad = !page_ok(pg);
		if (!bad) {
			mp = (volatile unsigned char *)mmap((caddr_t)0, 0x1000, PROT_READ, MAP_SHARED, memfd, (off_t)pg);
			bad = mp == (volatile unsigned char *)-1;
		}
	}
	if (bad)
		return -1;
	v = mp[pa - pg];
	return v;
}

struct base { const char *what; unsigned long reg, mem; };
static const struct base bases[] = {
	{ "Nova/Mach32 or Mach64 in a TT (EmuTOS)", 0xFE900000UL, 0xFE800000UL },
	{ "Nova/ET4000 in a TT or Mega STE", 0xFEDC0000UL, 0xFEC00000UL },
	{ "CrazyDots in a TT or Mega STE", 0xFEBF0000UL, 0xFEC00000UL },
};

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
static const struct reg vga[] = {
	{ "VIDSUB (3C3)", 0x3C3 }, { "SEQ index (3C4)", 0x3C4 }, { "DAC mask (3C6)", 0x3C6 },
	{ "DAC state (3C7)", 0x3C7 }, { "DAC write index (3C8)", 0x3C8 },
	{ "Feature control (3CA)", 0x3CA }, { "Misc output (3CC)", 0x3CC },
	{ "GDC index (3CE)", 0x3CE }, { "CRTC index (3D4)", 0x3D4 },
	{ "CRTC index mono (3B4)", 0x3B4 },
};

static void hexline(unsigned long a, const unsigned char *b, const char *ok, int n)
{
	int i;
	printf("  %08lx:", a);
	for (i = 0; i < n; i++)
		if (ok[i]) printf(" %02x", b[i]); else printf(" --");
	printf("  ");
	for (i = 0; i < n; i++)
		putchar(ok[i] && b[i] >= 32 && b[i] < 127 ? b[i] : '.');
	putchar('\n');
}

static const char *ans(long v) { return v < 0 ? "nothing there" : "answers"; }

/*
 * "novaprobe mem": how much video memory a Mach64 has.
 *
 * The 4 MB linear aperture sits at LIN (CONFIG_CNTL 0x15, as the card's
 * own driver and Xnova set it).  A tag goes to one place in each 256 KB
 * of it and all are read back: memory that is there holds its own tag,
 * an address that only repeats lower memory shows a later tag there, and
 * one with nothing behind it holds nothing.  Done twice: with the size
 * field of MEM_CNTL as found, and with it at "4 MB".  The bytes written
 * over and both registers are put back.
 */
#define REGB	0xFE900000UL
#define LIN	0xFEC00000UL
#define NSTEP	16
#define STEP	0x40000UL
#define TAGAT	0x40		/* within the step's first page */

static volatile unsigned char *mapw(unsigned long pa)
{
	caddr_t p = mmap((caddr_t)0, 0x1000, PROT_READ | PROT_WRITE, MAP_SHARED,
			 memfd, (off_t)(pa & ~0xFFFUL));
	return p == (caddr_t)-1 ? NULL : (volatile unsigned char *)p;
}

static const char *sizename(int f)
{
	static const char *n[8] = { "512 KB", "1 MB", "2 MB", "4 MB", "6 MB", "8 MB", "?", "?" };
	return n[f & 7];
}

static void tagpass(const char *title)
{
	volatile unsigned char *pg[NSTEP];
	unsigned char keep[NSTEP][4], got[NSTEP][4];
	int ok[NSTEP], src[NSTEP], i, k, own = 0, first = -1;

	printf("\n%s\n", title);
	for (i = 0; i < NSTEP; i++) {
		pg[i] = NULL;
		ok[i] = page_ok(LIN + i * STEP);
		if (ok[i] && (pg[i] = mapw(LIN + i * STEP)) == NULL)
			ok[i] = 0;
	}
	for (i = 0; i < NSTEP; i++)
		if (ok[i])
			for (k = 0; k < 4; k++)
				keep[i][k] = pg[i][TAGAT + k];
	for (i = 0; i < NSTEP; i++)
		if (ok[i]) {
			pg[i][TAGAT] = 0xA0 + i;
			pg[i][TAGAT + 1] = ~(0xA0 + i);
			pg[i][TAGAT + 2] = 0x5A;
			pg[i][TAGAT + 3] = 0xC3;
		}
	for (i = 0; i < NSTEP; i++)
		if (ok[i])
			for (k = 0; k < 4; k++)
				got[i][k] = pg[i][TAGAT + k];
	for (i = NSTEP - 1; i >= 0; i--)
		if (ok[i])
			for (k = 0; k < 4; k++)
				pg[i][TAGAT + k] = keep[i][k];
	for (i = 0; i < NSTEP; i++) {
		unsigned long at = i * STEP;
		src[i] = -1;
		printf("  %4lu KB up (%08lx): ", at >> 10, LIN + at + TAGAT);
		if (!ok[i]) {
			printf("nothing answers\n");
			continue;
		}
		if (got[i][0] >= 0xA0 && got[i][0] < 0xA0 + NSTEP &&
		    got[i][1] == (unsigned char)~got[i][0] && got[i][2] == 0x5A && got[i][3] == 0xC3)
			src[i] = got[i][0] - 0xA0;
		if (src[i] == i) {
			printf("memory of its own\n");
			own++;
			if (first < 0) first = i;
		} else if (src[i] >= 0)
			printf("the same memory as %lu KB up\n", (unsigned long)src[i] * STEP >> 10);
		else
			printf("holds nothing (wrote %02x %02x 5a c3, reads %02x %02x %02x %02x)\n",
			       0xA0 + i, (unsigned char)~(0xA0 + i), got[i][0], got[i][1], got[i][2], got[i][3]);
		munmap((caddr_t)pg[i], 0x1000);
	}
	printf("  = %d of %d places are memory of their own: ", own, NSTEP);
	if (own == 0)
		printf("no video memory answers here\n");
	else if (src[0] > 0)
		printf("%lu KB that repeats\n", (unsigned long)src[0] * STEP >> 10);
	else
		printf("%lu KB%s\n", (unsigned long)own * STEP >> 10,
		       own == NSTEP ? " or more" : "");
}

static int memtest(void)
{
	volatile unsigned char *r4, *r5, *r6, *r7;
	unsigned char mc0, cc0, cc1;
	int st, i, eight;
	pid_t pid;

	printf("novaprobe mem (Atari System V): how much video memory a Mach64 has\n");
	if (!page_ok(REGB + 0x6000) || !page_ok(REGB + 0x5000) || !page_ok(REGB + 0x7000)) {
		printf("No card answers at %08lx: nothing to test.\n", REGB);
		return 1;
	}
	r4 = mapw(REGB + 0x4000);
	r5 = mapw(REGB + 0x5000);
	r6 = mapw(REGB + 0x6000);
	r7 = mapw(REGB + 0x7000);
	if (r4 == NULL || r5 == NULL || r6 == NULL || r7 == NULL) {
		printf("The card's registers cannot be mapped (errno %d).\n", errno);
		return 1;
	}
	if (r6[0xEEC] != 0xD7) {
		printf("No Mach64 GX here (CONFIG_CHIP_ID reads %02x, a GX is d7): not tested.\n", r6[0xEEC]);
		return 1;
	}
	/* A card nothing has set up since power-up answers on even addresses
	 * only (odd ones read ff): BUS_CNTL as Xnova and the card's own
	 * driver set it gives the odd ones, and is left like that. */
	eight = r6[0xEED] == 0xFF && r6[0xEEF] == 0xFF;
	if (eight) {
		r4[0xEEC] = 0xF1;
		r4[0xEED] = 0x20;
		r4[0xEEE] = 0x0E;
		r4[0xEEF] = 0x89;
		printf("The card answered on even addresses only (nothing has set it up since power-up):\n"
		       "BUS_CNTL set as Xnova sets it (f1 20 0e 89) and left so; odd addresses now %s.\n",
		       r6[0xEED] == 0xFF && r6[0xEEF] == 0xFF ? "STILL do not answer" : "answer");
	}
	mc0 = r5[0x2EC];
	cc0 = r6[0xAEC];
	cc1 = r6[0xAED];
	printf("As found: CONFIG_CNTL %02x %02x (the aperture is %s), MEM_CNTL %02x %02x %02x %02x (size field %d = %s)\n",
	       cc0, cc1, (cc0 & 3) ? "on" : "off", mc0, r5[0x2ED], r5[0x2EE], r5[0x2EF], mc0 & 7, sizename(mc0));
	printf("CONFIG_STAT0 %02x %02x %02x %02x: memory type code %d, DAC type %d, bus type %d\n",
	       r7[0x2EC], r7[0x2ED], r7[0x2EE], r7[0x2EF],
	       r7[0x2EC] >> 3 & 7, r7[0x2ED] >> 1 & 7, r7[0x2EC] & 7);
	fflush(stdout);

	r6[0xAEC] = 0x15;		/* 4 MB aperture at ISA 4 MB */
	r6[0xAED] = 0x00;
	printf("\nWhat answers in the aperture, one sign for each 64 KB (# answers, . nothing there):\n");
	for (i = 0; i < 64; i++) {
		if (i % 16 == 0)
			printf("  %08lx  ", LIN + i * 0x10000UL);
		putchar(page_ok(LIN + i * 0x10000UL) ? '#' : '.');
		if (i % 16 == 15)
			putchar('\n');
	}
	fflush(stdout);
	/* the writes in a child: whatever happens to it, the registers go back */
	pid = fork();
	if (pid == 0) {
		tagpass("With MEM_CNTL as found:");
		r5[0x2EC] = (mc0 & 0xF8) | 3;
		tagpass("With MEM_CNTL's size field at 4 MB:");
		fflush(stdout);
		_exit(0);
	}
	if (pid < 0 || waitpid(pid, &st, 0) < 0 || st != 0)
		printf("\nThe test did not finish (status %04x).\n", st);
	r5[0x2EC] = mc0;
	r6[0xAEC] = cc0;
	r6[0xAED] = cc1;
	printf("\nPut back: CONFIG_CNTL %02x %02x, MEM_CNTL %02x.\n", r6[0xAEC], r6[0xAED], r5[0x2EC]);
	return 0;
}

int main(int argc, char **argv)
{
	unsigned i, j;
	int found = -1;

	memfd = open("/dev/mem", argc > 1 ? O_RDWR : O_RDONLY);
	if (memfd < 0) {
		fprintf(stderr, "novaprobe: cannot open /dev/mem (errno %d): run it as root\n", errno);
		return 1;
	}
	if (argc > 1) {
		if (strcmp(argv[1], "mem")) {
			fprintf(stderr, "usage: novaprobe [mem]\n");
			return 2;
		}
		return memtest();
	}
	printf("novaprobe (Atari System V): Nova graphics card probe (read-only)\n");
	printf("\nAddresses (register base + VIDSUB 0x3C3, memory base, memory base + 0x80000):\n");
	for (i = 0; i < sizeof bases / sizeof bases[0]; i++) {
		long r = rb(bases[i].reg + 0x3C3);
		printf("  %-42s reg %08lx: %s  mem %08lx: %s  +80000: %s\n", bases[i].what,
		       bases[i].reg, ans(r), bases[i].mem, ans(rb(bases[i].mem)),
		       ans(rb(bases[i].mem + 0x80000UL)));
		if (r >= 0 && found < 0)
			found = i;
	}
	for (i = 0; i < sizeof bases / sizeof bases[0]; i++) {
		unsigned long b = bases[i].reg;
		if (rb(b + 0x3C3) < 0)
			continue;
		printf("\n== %s, registers at %08lx\n", bases[i].what, b);
		printf("VGA registers that read without an index:\n");
		for (j = 0; j < sizeof vga / sizeof vga[0]; j++) {
			long v = rb(b + vga[j].port);
			if (v < 0) printf("  %-24s nothing there\n", vga[j].name);
			else printf("  %-24s %02lx\n", vga[j].name, v);
		}
		printf("Mach64 registers (32 bits, bytes port+0..+3; the value low byte first):\n");
		for (j = 0; j < sizeof m64 / sizeof m64[0]; j++) {
			long v[4]; int k, bad = 0;
			for (k = 0; k < 4; k++) {
				v[k] = rb(b + m64[j].port + k);
				bad |= v[k] < 0;
			}
			if (bad) {
				printf("  %-22s %04x: nothing there\n", m64[j].name, m64[j].port);
				continue;
			}
			printf("  %-22s %04x: %02lx %02lx %02lx %02lx = %08lx\n", m64[j].name, m64[j].port,
			       v[0], v[1], v[2], v[3],
			       (unsigned long)v[0] | (unsigned long)v[1] << 8 |
			       (unsigned long)v[2] << 16 | (unsigned long)v[3] << 24);
		}
		printf("  (Mach64 GX: CONFIG_CHIP_ID low byte d7)\n");
		printf("Mach32 (bytes): CONFIG_STATUS_1 12EE %02lx %02lx, SCRATCH_PAD_1 56EE %02lx %02lx,"
		       " MEM_CFG 5EEE %02lx %02lx\n",
		       rb(b + 0x12EE), rb(b + 0x12EF), rb(b + 0x56EE), rb(b + 0x56EF),
		       rb(b + 0x5EEE), rb(b + 0x5EEF));
	}
	if (found >= 0) {
		unsigned long rom = bases[found].mem + 0xC0000UL, a;
		static unsigned char buf[65536];
		static char ok[65536];
		long bad = 0;
		FILE *f;
		for (a = 0; a < 65536UL; a++) {
			long v = rb(rom + a);
			ok[a] = v >= 0;
			buf[a] = v < 0 ? 0xFF : (unsigned char)v;
			bad += v < 0;
		}
		printf("\nVideo BIOS ROM at %08lx (64 KB, %ld bytes not there):\n", rom, bad);
		for (a = 0; a < 0x100; a += 16)
			hexline(rom + a, buf + a, ok + a, 16);
		printf("  ROM signature 55 AA: %s; ATI magic \"761295520\" at +0x31: %s\n",
		       buf[0] == 0x55 && buf[1] == 0xAA ? "yes" : "no",
		       memcmp(buf + 0x31, "761295520", 9) == 0 ? "yes" : "no");
		if ((f = fopen("NOVAROM.BIN", "wb")) != NULL) {
			fwrite(buf, 1, sizeof buf, f);
			fclose(f);
			printf("  written to NOVAROM.BIN\n");
		}
	} else {
		printf("\nNo Nova register base answered: nothing more to read.\n");
	}
	return 0;
}
