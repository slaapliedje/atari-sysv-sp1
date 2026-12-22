/*
 * ubtool - the USB driver's control device, /dev/ub0 (ubioc.h):
 *
 *   ubtool start            set the stack going, poll once
 *   ubtool poll [N]         poll the hubs N times, half a second apart
 *   ubtool devs             the devices
 *   ubtool stor             the mass storage devices
 *   ubtool read UNIT LBA N  N blocks from LBA of storage UNIT, hex dump
 *   ubtool dd UNIT LBA N    the same, raw, to stdout
 *   ubtool start netusbee   the same on the NetUSBee (the kernel's own default
 *                           is the Lightning VME when both are in; at boot
 *                           /etc/init.d/ub starts the bus /etc/default/ub
 *                           names); ubtool stop = the stack down
 *   ubtool daemon           serve the disk devices and poll the hubs (UBIOC_WORK);
 *                           exits at once when there is no host controller
 *   ubtool status           the state and the bus; exit 1 = no host controller
 *   ubtool hid              the keyboards and mice
 *   ubtool ikbd HH ...      bytes as from the keyboard controller (root)
 *   ubtool joy              the joysticks (/dev/joyN)
 *   ubtool joy N [SECONDS]  joystick N's controls by name, a line when a
 *                           button or hat changes or an axis changes zone
 *   ubtool joy N SECONDS raw  every report that differs, as numbers
 */
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <errno.h>
#include "ubioc.h"

/* Only printf, perror and system calls from the C library: the AMIX
 * cross headers lay FILE out differently from ASV's runtime libc, so
 * anything that touches a FILE (putchar, fwrite, fprintf(stderr)) wrecks
 * stdio; and no malloc, strtoul, strerror, sleep (poll instead). */
#include <poll.h>
static unsigned char rwbuf[UB_RWMAX];

static unsigned long
number(s)
char *s;
{
	unsigned long v = 0;
	int base = 10;

	if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
		base = 16, s += 2;
	for (; *s; s++) {
		int c = *s >= 'a' ? *s - 'a' + 10 : *s >= 'A' ? *s - 'A' + 10 : *s - '0';
		if (c < 0 || c >= base)
			break;
		v = v * base + c;
	}
	return v;
}

static int fd;

static void
fail(what)
char *what;
{
	perror(what);
	exit(1);
}

static void
devs()
{
	static struct ub_devinfo d[UB_NDEV];
	int i;

	if (ioctl(fd, UBIOC_DEVS, d) < 0)
		fail("UBIOC_DEVS");
	for (i = 0; i < UB_NDEV; i++)
		if (d[i].present)
			printf("dev %d: addr %d  %04x:%04x  class %d  \"%s\" \"%s\" \"%s\"%s\n", i,
			    d[i].addr, d[i].vid, d[i].pid, d[i].class, d[i].mf, d[i].prod, d[i].serial,
			    d[i].hub ? " (hub)" : "");
}

static void
stor()
{
	static struct ub_storinfo s[UB_NSTOR];
	int i;

	if (ioctl(fd, UBIOC_STOR, s) < 0)
		fail("UBIOC_STOR");
	for (i = 0; i < UB_NSTOR; i++)
		if (s[i].present)
			printf("stor %d: dev %d  %s %s %s  %lu blocks of %lu (%lu MB)%s%s\n", i, s[i].devaddr,
			    s[i].vendor, s[i].product, s[i].rev, s[i].blocks, s[i].blocksize,
			    s[i].blocks / 2048 * s[i].blocksize / 512,
			    s[i].removable ? ", removable" : "", s[i].ready ? "" : ", not ready");
}

static void
read_blocks(unit, lba, n, raw)
int unit, raw;
unsigned long lba, n;
{
	struct ub_rw rw;
	unsigned char *buf;
	unsigned long k;

	if (n * 512 > UB_RWMAX) {
		printf("at most %d blocks\n", UB_RWMAX / 512);
		return;
	}
	buf = rwbuf;
	rw.unit = unit;
	rw.lba = lba;
	rw.n = n;
	rw.buf = (char *)buf;
	if (ioctl(fd, UBIOC_RD, &rw) < 0)
		fail("UBIOC_RD");
	if (raw) {
		write(1, buf, n * 512);
		return;
	}
	for (k = 0; k < n * 512; k++) {
		if (k % 16 == 0)
			printf("%06lx:", lba * 512 + k);
		printf(" %02x", buf[k]);
		if (k % 16 == 15)
			printf("\n");
	}
}

int
main(argc, argv)
int argc;
char **argv;
{
	int n, i, r;

	if (argc < 2) {
		printf("usage: ubtool start [lightning|netusbee]|stop|poll [N]|devs|stor|read UNIT LBA N|dd UNIT LBA N|stats|daemon|hid|joy [N [SECONDS [raw]]]|ikbd HH ...\n");
		return 2;
	}
	if ((fd = open("/dev/ub0", O_RDWR)) < 0)
		fail("/dev/ub0");
	if (strcmp(argv[1], "start") == 0) {
		n = 0;
		if (argc > 2) {
			if (strcmp(argv[2], "lightning") == 0)
				n = UB_BUS_LIGHTNING;
			else if (strcmp(argv[2], "netusbee") == 0)
				n = UB_BUS_NETUSBEE;
			else {
				printf("ubtool start: the bus is lightning or netusbee\n");
				return 2;
			}
		}
		if (ioctl(fd, UBIOC_START, n) < 0)
			fail("UBIOC_START");
		devs();
	} else if (strcmp(argv[1], "stop") == 0) {
		if (ioctl(fd, UBIOC_STOP, 0) < 0)
			fail("UBIOC_STOP");
	} else if (strcmp(argv[1], "poll") == 0) {
		n = argc > 2 ? (int)number(argv[2]) : 1;
		for (i = 0; i < n; i++) {
			if (ioctl(fd, UBIOC_POLL, 0) < 0)
				fail("UBIOC_POLL");
			if (i + 1 < n)
				poll((struct pollfd *)0, 0, 1000);
		}
		devs();
	} else if (strcmp(argv[1], "devs") == 0)
		devs();
	else if (strcmp(argv[1], "stor") == 0)
		stor();
	else if ((strcmp(argv[1], "read") == 0 || strcmp(argv[1], "dd") == 0) && argc == 5)
		read_blocks((int)number(argv[2]), number(argv[3]), number(argv[4]),
		    argv[1][0] == 'd');
	else if (strcmp(argv[1], "stats") == 0) {
		struct ub_stats t;

		if (ioctl(fd, UBIOC_STATS, &t) < 0) {
			perror("ubtool stats");
			return 1;
		}
		printf("disk commands %lu, chip jobs %lu, %lu bytes\n", t.cmds, t.jobs, t.bytes);
		printf("sent again %lu, %lu of them after a nap; looks while waiting %lu\n", t.resends, t.naps, t.polls);
		printf("ms: sending %lu, napping %lu, waiting %lu, copying %lu\n", t.t_send, t.t_nap, t.t_wait, t.t_copy);
		printf("read-ahead: %lu fetches, %lu requests served from it\n", t.ra_fills, t.ra_hits);
	} else if (strcmp(argv[1], "hid") == 0) {
		static struct ub_hidinfo h[UB_NHID];

		if (ioctl(fd, UBIOC_HID, h) < 0)
			fail("UBIOC_HID");
		for (i = 0; i < UB_NHID; i++)
			if (h[i].present)
				printf("hid %d: USB %s, device %d, %lu polls, %lu reports\n", i,
				    h[i].kind == 1 ? "keyboard" : "mouse", h[i].devaddr, h[i].polls, h[i].reports);
		for (i = 0; i < UB_NHID && !h[i].present; i++)
			;
		if (i == UB_NHID)
			printf("no USB keyboard or mouse\n");
		else
			printf("%lu bytes given to the ikbd driver\n", h[0].ikbd_bytes);
	} else if (strcmp(argv[1], "joy") == 0 && argc > 2) {
		static char *un[] = { "?", "X", "Y", "Z", "Rx", "Ry", "Rz", "Slider", "Dial", "Wheel",
			"Rudder", "Throttle", "Accel", "Brake", "Hat" };
		static struct ub_joyinfo ji[UB_NJOY];
		static struct ub_joystate st, was;
		static char name[] = "/dev/joy0";
		int jfd, secs = argc > 3 ? (int)number(argv[3]) : 10, t;

		n = (int)number(argv[2]);
		if (n < 0 || n >= UB_NJOY) {
			printf("ubtool joy: joysticks are 0 to %d\n", UB_NJOY - 1);
			return 2;
		}
		if (ioctl(fd, UBIOC_JOYINFO, ji) < 0)
			fail("UBIOC_JOYINFO");
		name[8] = '0' + n;
		if ((jfd = open(name, O_RDONLY)) < 0)
			fail(name);
		if (ji[n].present) {
			printf("axes:");
			for (i = 0; i < ji[n].naxes; i++)
				printf(" %s", un[ji[n].axis_usage[i] < 15 ? ji[n].axis_usage[i] : 0]);
			printf("\n");
		}
		if (argc > 4 && strcmp(argv[4], "raw") == 0) {
			for (t = 0; t < secs * 20; t++) {
				if (read(jfd, (char *)&st, sizeof st) != sizeof st)
					fail("read");
				if (t == 0 || st.reports != was.reports || st.present != was.present) {
					if (!st.present)
						printf("no joystick\n");
					else {
						printf("%lu:", st.reports);
						for (i = 0; i < st.naxes; i++)
							printf(" %d", st.axis[i]);
						printf(" |");
						for (i = 0; i < st.nhats; i++)
							printf(" %d", st.hat[i]);
						printf(" | %08lx %08lx\n", st.buttons[1], st.buttons[0]);
					}
					was = st;
				}
				poll((struct pollfd *)0, 0, 50);
			}
		} else {
			/*
			 * By name, and quiet while nothing is touched: an axis is
			 * low, middle or high, and has to pass a zone's edge by
			 * some way before it counts as back.
			 */
			static char *zn[] = { "low", "middle", "high" };
			static char *hn[] = { "up", "up-right", "right", "down-right", "down",
				"down-left", "left", "up-left" };
			static int zone[UB_JOY_AXES];
			int z, v, first = 1;

			for (t = 0; t < secs * 20; t++) {
				if (read(jfd, (char *)&st, sizeof st) != sizeof st)
					fail("read");
				if (!st.present) {
					if (first || was.present)
						printf("no joystick\n");
					was = st;
					first = 0;
					fflush(stdout);
					poll((struct pollfd *)0, 0, 50);
					continue;
				}
				if (first || !was.present) {
					for (i = 0; i < st.naxes; i++) {
						v = st.axis[i];
						zone[i] = v < -16384 ? 0 : v > 16384 ? 2 : 1;
						printf("%s is %s (%d)\n", un[ji[n].axis_usage[i] < 15 ? ji[n].axis_usage[i] : 0],
						    zn[zone[i]], v);
					}
					for (i = 0; i < st.nbuttons; i++)
						if (st.buttons[i >> 5] >> (i & 31) & 1)
							printf("button %d is on\n", i);
					printf("move or press something\n");
				} else {
					for (i = 0; i < st.naxes; i++) {
						v = st.axis[i];
						z = zone[i];
						if (z != 0 && v < -20000)
							z = 0;
						else if (z != 2 && v > 20000)
							z = 2;
						else if (z != 1 && v > -10000 && v < 10000)
							z = 1;
						if (z != zone[i]) {
							zone[i] = z;
							printf("%s %s (%d)\n", un[ji[n].axis_usage[i] < 15 ? ji[n].axis_usage[i] : 0],
							    zn[z], v);
						}
					}
					for (i = 0; i < st.nhats; i++)
						if (st.hat[i] != was.hat[i]) {
							if (st.nhats > 1)
								printf("hat %d %s\n", i, st.hat[i] < 0 || st.hat[i] > 7 ? "centre" : hn[st.hat[i]]);
							else
								printf("hat %s\n", st.hat[i] < 0 || st.hat[i] > 7 ? "centre" : hn[st.hat[i]]);
						}
					for (i = 0; i < st.nbuttons; i++)
						if ((st.buttons[i >> 5] ^ was.buttons[i >> 5]) >> (i & 31) & 1)
							printf("button %d %s\n", i, st.buttons[i >> 5] >> (i & 31) & 1 ? "on" : "off");
				}
				was = st;
				first = 0;
				fflush(stdout);
				poll((struct pollfd *)0, 0, 50);
			}
		}
	} else if (strcmp(argv[1], "joy") == 0) {
		static struct ub_joyinfo ji[UB_NJOY];
		int any = 0;

		if (ioctl(fd, UBIOC_JOYINFO, ji) < 0)
			fail("UBIOC_JOYINFO");
		for (i = 0; i < UB_NJOY; i++)
			if (ji[i].present) {
				any = 1;
				printf("joy %d: %04x:%04x \"%s\", device %d: %d axes, %d hats, %d buttons; %lu polls, %lu reports\n",
				    i, ji[i].vid, ji[i].pid, ji[i].prod, ji[i].devaddr, ji[i].naxes, ji[i].nhats,
				    ji[i].nbuttons, ji[i].polls, ji[i].reports);
			}
		if (!any)
			printf("no USB joystick\n");
	} else if (strcmp(argv[1], "ikbd") == 0 && argc > 2) {
		struct ub_ikbd k;

		k.n = 0;
		for (i = 2; i < argc && k.n < sizeof k.b; i++)
			k.b[k.n++] = (unsigned char)number(argv[i]);
		if (ioctl(fd, UBIOC_IKBD, &k) < 0)
			fail("UBIOC_IKBD");
	} else if (strcmp(argv[1], "daemon") == 0) {
		/* nothing to serve on a TT without a host controller: the
		 * process would only cost memory and a wakeup every half
		 * second */
		r = ioctl(fd, UBIOC_STATUS, 0);
		if (r < 0 || (r & 0xff) == UB_NOCHIP || (r & 0xff) > UB_RUNNING) {
			printf("ubtool daemon: no USB host controller\n");
			return 1;
		}
		/* each call serves what is queued, polls the hubs and waits
		 * for the next request, half a second at most */
		for (;;)
			if (ioctl(fd, UBIOC_WORK, 0) < 0 && errno != EINTR)
				fail("UBIOC_WORK");
	} else {
		r = ioctl(fd, UBIOC_STATUS, 0);
		/* the ub module not loaded: the kernel's empty ub driver
		 * answers every ioctl without doing anything */
		if (r < 0 || (r & 0xff) > UB_RUNNING) {
			printf("no USB driver loaded (no host controller?)\n");
			return 1;
		}
		printf("state %d on the %s\n", r & 0xff, (r >> 8) == UB_BUS_LIGHTNING ? "Lightning VME" :
		    (r >> 8) == UB_BUS_NETUSBEE ? "NetUSBee" : "no bus");
		if ((r & 0xff) == UB_NOCHIP)
			return 1;
	}
	return 0;
}
