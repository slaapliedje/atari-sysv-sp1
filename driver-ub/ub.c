/*
 * ub.c - USB for Atari System V: FreeMiNT's stack (usb.c, hub.c, the
 * ISP1160 host driver) under one driver, major 46:
 *
 *   /dev/ub0            minor 0, character: the control device.  A user
 *                       process drives the stack through it (ubtool:
 *                       UBIOC_START, then UBIOC_POLL every half second),
 *                       so the stack's waits are sleeps and its
 *                       enumeration runs in process context; ubtool lists
 *                       what is there and reads blocks.
 *   /dev/dsk/usbN       minor 16+N, block: mass storage unit N whole
 *   /dev/rdsk/usbN      minor 16+N, character: the same, raw (physiock)
 *
 * The kernel calls this driver the OLD way, as it does its own disk
 * drivers: a driver with a block side goes through cunix's gateway
 * (gen_copen, gen_read, gen_ioctl, gen_strategy...), which passes the
 * device number by value in the SVR3 form (major << 8 | minor), sets up
 * u.u_base/u_count/u_offset for read and write instead of passing a uio,
 * passes no credentials and no rvalp, and takes the error from u.u_error.
 * (A character-only driver is wired directly, the SVR4 way; this one was,
 * before it had /dev/dsk/usbN, and a version written the SVR4 way took the
 * machine down on every open of a disk minor: the device number read as
 * a pointer.)  So: entry points take dev by value, errors go to u.u_error,
 * raw I/O is physck/physio over the u-area, the ioctl's result to
 * u.u_rval1.
 *
 * The stack only ever runs from the ioctl path: a process in UBIOC_WORK
 * (ubtool daemon) takes the queued disk requests one at a time, does the
 * transfer through the class driver (ubstor.c), polls the hubs and waits
 * for more; the strategy routine only queues.  Running the stack from
 * the open or the read path instead (through spec_open, physiock) took
 * the TT down twice on 2026-10-18: the kernel stack there is too shallow
 * for the stack's buffers, is the likely reason.  One process uses the
 * stack at a time (ub_lock).  The Lightning VME's chip on the VME bus
 * first; the NetUSBee's through the cartridge port is next.
 *
 * Built on the PC (../kbuild.sh driver-ub/ub.c): one compilation unit,
 * the stack's files included below.
 */
#include <sys/types.h>
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/errno.h>
#include <sys/uio.h>
#include <sys/cred.h>
#include <sys/file.h>
#include <sys/open.h>
#include <sys/sysmacros.h>
#include <sys/iosystm.h>
#include <sys/cmn_err.h>
#include <sys/kmem.h>
#include <sys/buf.h>

/*
 * The u-area fields the old conventions use.  sys/user.h does not
 * compile with this compiler's headers (sigset_t and friends are hidden
 * from an ANSI compiler), so the fields are reached by their offsets in
 * this kernel's struct user, read off the kernel's own gen_ioctl,
 * physck and suser code: u_error the byte at 0x4d1, u_rval1 the int at
 * 0x4e4, u_procp the pointer at 0x4dc (u_cred is its p_cred, at 16).
 */
extern char u[];
#define UB_UERROR	(*(char *)(u + 0x4d1))
#define UB_URVAL1	(*(int *)(u + 0x4e4))
#define UB_UPROCP	(*(char **)(u + 0x4dc))
#define UB_UCRED	(*(struct cred **)(UB_UPROCP + 16))
/* no sys/ddi.h: it turns getminor into a function the kernel lacks */

#include "ub.h"
#include "usb.h"
#include "hub.h"
#include "usb_api.h"
#include "ubstor.h"
#include "ubhid.h"
#include "ubioc.h"
#include <sys/poll.h>

extern int drv_priv();
extern int ioprobe();

extern void biodone();
extern int physio(), physck();
extern int hertz;

int ub_state = UB_NOCHIP;
static int ub_open_count;

/* minors: 0 the control device, UB_DISKBASE + unit the storage units.
 * The minor is the low byte whether the number comes in the old form
 * (the gateway's) or the new (a buffer's b_edev). */
#define UB_DISKBASE	16
#define UB_JOYBASE	32		/* /dev/joyN: character only, read and ioctl */
#define UB_MINOR(dev)	((int)((dev) & 0xff))
#define UB_UNIT(dev)	(UB_MINOR(dev) - UB_DISKBASE)
#define UB_JOY(dev)	(UB_MINOR(dev) - UB_JOYBASE)
#define UB_ISJOY(dev)	(UB_JOY(dev) >= 0 && UB_JOY(dev) < UB_NJOY)
/* an old-style read's request (the gateway puts it there) */
#define UB_UBASE	(*(caddr_t *)(u + 0x4ec))
#define UB_UCOUNT	(*(int *)(u + 0x4f0))
#define UB_CHUNK	(64 * 1024)	/* bytes per class driver call */

/* the stack serves one process at a time */
static int ub_busy, ub_wanted;

static void
ub_lock()
{
	while (ub_busy) {
		ub_wanted = 1;
		sleep((caddr_t)&ub_busy, PRIBIO);
	}
	ub_busy = 1;
}

static void
ub_unlock()
{
	ub_busy = 0;
	if (ub_wanted) {
		ub_wanted = 0;
		wakeup((caddr_t)&ub_busy);
	}
}

/* ---- the kernel side of ub.h ---------------------------------------- */

/* ASV's cmn_err knows no l modifier ("%ld" came out as "d") nor %i:
 * the stack's formats go without them, a long being an int here */
void
ub_kprintf(fmt, a, b, c, d, e, f, g, h)
char *fmt;
long a, b, c, d, e, f, g, h;
{
	static char buf[200];
	char *p = buf;

	while (*fmt && p < buf + sizeof buf - 8) {
		if ((*p++ = *fmt++) != '%')
			continue;
		while (*fmt == '-' || (*fmt >= '0' && *fmt <= '9'))
			if (p < buf + sizeof buf - 8)
				*p++ = *fmt++;
			else
				fmt++;
		while (*fmt == 'l')
			fmt++;
		if (*fmt == 'i') {
			*p++ = 'd';
			fmt++;
		}
	}
	*p = 0;
	cmn_err(CE_CONT, buf, a, b, c, d, e, f, g, h);
}

void
ub_memset(p, c, n)
char *p;
int c;
unsigned n;
{
	while (n-- > 0)
		*p++ = c;
}

char *
strcat(d, s)
char *d, *s;
{
	char *r = d;

	while (*d)
		d++;
	while ((*d++ = *s++) != 0)
		;
	return r;
}

/* the little of sprintf the stack's dumps use: %s %c %d %ld %u %lu %x %lx %p */
int
sprintf(buf, fmt, a1, a2, a3, a4, a5, a6, a7, a8)
char *buf, *fmt;
long a1, a2, a3, a4, a5, a6, a7, a8;
{
	long args[8], v;
	char *o = buf, *s, tmp[24];
	int ai = 0, lng, i, neg;
	unsigned long u;

	args[0] = a1; args[1] = a2; args[2] = a3; args[3] = a4;
	args[4] = a5; args[5] = a6; args[6] = a7; args[7] = a8;
	while (*fmt) {
		if (*fmt != '%') {
			*o++ = *fmt++;
			continue;
		}
		fmt++;
		while (*fmt >= '0' && *fmt <= '9')
			fmt++;
		lng = 0;
		if (*fmt == 'l') {
			lng = 1;
			fmt++;
		}
		v = ai < 8 ? args[ai++] : 0;
		switch (*fmt++) {
		case 's':
			for (s = (char *)v; s && *s; s++)
				*o++ = *s;
			break;
		case 'c':
			*o++ = (char)v;
			break;
		case 'd':
			if (!lng)
				v = (int)v;
			neg = v < 0;
			u = neg ? -v : v;
			goto num10;
		case 'u':
			u = lng ? (unsigned long)v : (unsigned)v;
			neg = 0;
		num10:
			i = 0;
			do {
				tmp[i++] = '0' + u % 10;
			} while ((u /= 10) != 0);
			if (neg)
				*o++ = '-';
			while (i > 0)
				*o++ = tmp[--i];
			break;
		case 'x':
		case 'p':
			u = lng || fmt[-1] == 'p' ? (unsigned long)v : (unsigned)v;
			i = 0;
			do {
				tmp[i++] = "0123456789abcdef"[u & 15];
			} while ((u >>= 4) != 0);
			while (i > 0)
				*o++ = tmp[--i];
			break;
		case '%':
			*o++ = '%';
			ai--;
			break;
		default:
			*o++ = '?';
		}
	}
	*o = 0;
	return o - buf;
}

/* the stack, one compilation unit */
#include "ub_io.c"
#include "usb.c"
#include "hub.c"
#include "ucd.c"
#include "udd.c"
#include "isp116x.c"
#include "ubstor.c"
#include "ubjoy.c"
#include "ubhid.c"

/* ---- the driver ------------------------------------------------------ */

static char *
ub_busname(bus)
int bus;
{
	return bus == UB_LIGHTNING ? "Lightning VME" : bus == UB_NETUSBEE ? "NetUSBee" : "no bus";
}

/* the chip on the given bus, or -1.  The Lightning VME: its address
 * register answers (an empty VME slot bus-errors) and the chip behind it
 * says 0x61xx; the NetUSBee: the cartridge port always answers, the chip
 * ID decides. */
static int
ub_probe(bus)
int bus;
{
	int v;

	if (bus == UB_LIGHTNING && ioprobe(IOP_READ | IOP_SHORT, (caddr_t)0xFEFF8004, &v) != 0)
		return -1;
	return ub_io_init(bus);
}

int
ubinit()
{
	if (ub_probe(UB_LIGHTNING) == 0 || ub_probe(UB_NETUSBEE) == 0) {
		ub_state = UB_CHIP;
		cmn_err(CE_CONT, "ub0: ISP1160 USB host controller on the %s\n", ub_busname(ub_bus));
	} else
		cmn_err(CE_CONT, "ub0: no USB host controller\n");
	return 0;
}

static int ub_start();
static void ub_poll_hubs();

/* a storage unit that is there and ready, or 0 */
static struct ub_stor *
ub_unit(dev)
dev_t dev;
{
	int unit = UB_UNIT(dev);
	struct ub_stor *s;

	if (unit < 0 || unit >= UB_STOR_MAX)
		return (struct ub_stor *)0;
	s = &ub_stor[unit];
	if (s->dev == (struct usb_device *)0 || !s->ready || s->blocksize == 0)
		return (struct ub_stor *)0;
	return s;
}

/* ARGSUSED */
int
ubopen(dev, flag, otyp)
dev_t dev;
int flag, otyp;
{
	if (ub_state == UB_NOCHIP) {
		UB_UERROR = ENXIO;
		return 0;
	}
	if (UB_MINOR(dev) == 0) {
		if (otyp != OTYP_CHR)
			UB_UERROR = ENXIO;
		else
			ub_open_count++;
		return 0;
	}
	if (UB_ISJOY(dev)) {
		/* a joystick's place: open whether one is in or not (its
		 * state then says present 0) */
		if (otyp != OTYP_CHR)
			UB_UERROR = ENXIO;
		return 0;
	}
	if (otyp != OTYP_CHR && otyp != OTYP_BLK) {
		UB_UERROR = ENXIO;
		return 0;
	}
	/* a storage unit the daemon has found; nothing runs here */
	if (ub_unit(dev) == (struct ub_stor *)0)
		UB_UERROR = ENXIO;
	return 0;
}

/* ARGSUSED */
int
ubclose(dev, flag, otyp)
dev_t dev;
int flag, otyp;
{
	if (UB_MINOR(dev) == 0 && ub_open_count > 0)
		ub_open_count--;
	return 0;
}

static int ub_udd_registered;
static int ub_held;		/* UBIOC_STOP: the daemon leaves the stack down */

#define UB_BOUNCE	(16 * 1024)	/* a raw request's kernel buffer */
static char *ub_bounce;

/*
 * Read-ahead.  Every disk command costs some 16 ms before its first
 * byte, and pcfs reads its files a 512-byte block at a time: 23 KB/s on
 * a TT where larger requests do 60 to 80.  So a small cache read that
 * goes on where the last one ended fetches UB_RABYTES, and the reads
 * after it are served from there.  Not more than 8 KB (0.1 s): the
 * stack is locked meanwhile, and a USB mouse waits for it.  Good while
 * ub_stor_gen stands (no write, no device come or gone).
 */
#define UB_RABYTES	(8 * 1024)
static char *ub_rabuf;
static struct ub_stor *ub_ras;		/* whose blocks, 0: none */
static unsigned long ub_ralba, ub_ran, ub_ragen;
static struct ub_stor *ub_rans;		/* the last small read's unit */
static unsigned long ub_ranext;		/* and the block after it */

/* The stack's memory, taken from the kernel the first time the stack
 * starts: the device table (32 devices, 82 KB), the configuration
 * descriptor buffer and the raw I/O bounce buffer.  Static arrays would
 * sit in the kernel's bss on every TT, with or without a host
 * controller (the NetUSBee's access pad is ub_io_init's, taken when
 * that card is found). */
static int
ub_mem()
{
	if (usb_dev != (struct usb_device *)0)
		return 0;
	usb_dev = (struct usb_device *)kmem_alloc(sizeof(struct usb_device) * USB_MAX_DEVICE, KM_SLEEP);
	usb_cfgbuf = (unsigned char *)kmem_alloc(USB_CONFIG_BUFFER_SIZE, KM_SLEEP);
	ub_bounce = (char *)kmem_alloc(UB_BOUNCE, KM_SLEEP);
	ub_rabuf = (char *)kmem_alloc(UB_RABYTES, KM_SLEEP);	/* can do without */
	if (usb_dev == (struct usb_device *)0 || usb_cfgbuf == (unsigned char *)0 ||
	    ub_bounce == (char *)0) {
		cmn_err(CE_WARN, "ub0: no memory for the USB stack");
		return ENOMEM;
	}
	return 0;
}

static int
ub_start()
{
	int r;

	if (ub_state == UB_RUNNING)
		return 0;
	if (ub_state == UB_NOCHIP)
		return ENXIO;
	if ((r = ub_mem()) != 0)
		return r;
	usb_init();
	if (!ub_udd_registered) {
		ub_stor_init();
		ub_hid_init();
		ub_udd_registered = 1;
	}
	if (ub_hcd_init() < 0)
		return EIO;
	ub_state = UB_RUNNING;
	return 0;
}

/* the stack down: every device gone for its class driver, the host
 * controller stopped and unregistered, so ub_start can bring it up again
 * (on another bus, see ub_setbus) */
static void
ub_stop()
{
	struct usb_device *root;
	int i;

	if (ub_state != UB_RUNNING)
		return;
	if ((root = ub_root_hub()) != (struct usb_device *)0) {
		for (i = 0; i < root->maxchild; i++) {
			if (root->children[i])
				usb_disconnect(root->children[i]);
			root->children[i] = NULL;
		}
		if (root->privptr)
			usb_hub_disconnect(root);
	}
	ub_hcd_stop();
	ub_state = UB_CHIP;
}

/* the chip on another bus (the stack stopped first); when it is not
 * there, back to the one in use */
static int
ub_setbus(bus)
int bus;
{
	int old = ub_bus;

	if (ub_state == UB_RUNNING && bus == ub_bus)
		return 0;
	ub_stop();
	if (ub_probe(bus) == 0) {
		ub_state = UB_CHIP;
		cmn_err(CE_CONT, "ub0: ISP1160 USB host controller on the %s\n", ub_busname(bus));
		return 0;
	}
	ub_state = old && ub_probe(old) == 0 ? UB_CHIP : UB_NOCHIP;
	return ENXIO;
}

static void
ub_poll_hubs()
{
	int i;

	for (i = 0; i < USB_MAX_HUB; i++) {
		struct usb_hub_device *hub = usb_get_hub_index(i);

		if (hub)
			usb_hub_events(hub);
	}
}

static void
ub_strcpy_n(d, s, n)
char *d, *s;
int n;
{
	while (--n > 0 && *s)
		*d++ = *s++;
	*d = 0;
}

static int
ub_devs(arg)
caddr_t arg;
{
	static struct ub_devinfo info[UB_NDEV];
	int i;

	ub_memset((char *)info, 0, sizeof info);
	for (i = 0; i < USB_MAX_DEVICE && i < UB_NDEV; i++) {
		struct usb_device *d = usb_get_dev_index(i);

		if (d == (struct usb_device *)0)
			continue;
		info[i].present = 1;
		info[i].addr = d->devnum;
		info[i].hub = d->maxchild != 0;
		info[i].vid = d->descriptor.idVendor;
		info[i].pid = d->descriptor.idProduct;
		info[i].class = d->descriptor.bDeviceClass;
		ub_strcpy_n(info[i].mf, d->mf, sizeof info[i].mf);
		ub_strcpy_n(info[i].prod, d->prod, sizeof info[i].prod);
		ub_strcpy_n(info[i].serial, d->serial, sizeof info[i].serial);
	}
	return copyout((caddr_t)info, arg, sizeof info) ? EFAULT : 0;
}

static int
ub_storlist(arg)
caddr_t arg;
{
	static struct ub_storinfo info[UB_NSTOR];
	int i;

	ub_memset((char *)info, 0, sizeof info);
	for (i = 0; i < UB_STOR_MAX && i < UB_NSTOR; i++) {
		struct ub_stor *s = &ub_stor[i];

		if (s->dev == (struct usb_device *)0)
			continue;
		info[i].present = 1;
		info[i].ready = s->ready;
		info[i].removable = s->removable;
		info[i].devaddr = s->dev->devnum;
		info[i].blocks = s->blocks;
		info[i].blocksize = s->blocksize;
		ub_strcpy_n(info[i].vendor, s->vendor, sizeof info[i].vendor);
		ub_strcpy_n(info[i].product, s->product, sizeof info[i].product);
		ub_strcpy_n(info[i].rev, s->rev, sizeof info[i].rev);
	}
	return copyout((caddr_t)info, arg, sizeof info) ? EFAULT : 0;
}

static int
ub_rw(arg, write)
caddr_t arg;
int write;
{
	struct ub_rw rw;
	struct ub_stor *s;
	char *buf;
	unsigned long bytes;
	int r = 0;

	if (copyin(arg, (caddr_t)&rw, sizeof rw))
		return EFAULT;
	if (rw.unit < 0 || rw.unit >= UB_STOR_MAX)
		return EINVAL;
	s = &ub_stor[rw.unit];
	if (s->dev == (struct usb_device *)0 || !s->ready)
		return ENXIO;
	bytes = rw.n * s->blocksize;
	if (rw.n == 0 || bytes > UB_RWMAX || rw.lba + rw.n > s->blocks)
		return EINVAL;
	buf = kmem_alloc(bytes, KM_SLEEP);
	if (write && copyin((caddr_t)rw.buf, buf, bytes))
		r = EFAULT;
	else if ((write ? ub_stor_write(s, rw.lba, rw.n, (unsigned char *)buf)
	    : ub_stor_read(s, rw.lba, rw.n, (unsigned char *)buf)) < 0)
		r = EIO;
	else if (!write && copyout(buf, (caddr_t)rw.buf, bytes))
		r = EFAULT;
	kmem_free(buf, bytes);
	return r;
}

static int ub_work();

/*
 * The kernel's ikbd driver (ikbdint, the ACIA's interrupt) puts each
 * byte from the keyboard controller into a ring the X server reads
 * through /dev/ikbd (ik_rdbuf, ik_rdin/ik_rdout/ik_rdcount, wakeup and
 * pollwakeup) while the device is open, and gives it to the console's
 * termin (ikbd_func) otherwise.  A USB keyboard's or mouse's bytes go
 * the same way, from here, at spl7 so the ACIA's interrupt and the ring
 * stay consistent; the whole record at once, so a mouse record is not
 * split by a real one (a real record being received byte by byte while
 * this is called can still be split: the two mice are not for use at
 * the same instant).
 */
extern unsigned char *ik_rdin, *ik_rdend, ik_rdbuf[];
extern int ik_rdsize, ik_rdcount, ik_isopen, ik_lost;
extern void (*ikbd_func)();
extern char ikbd_pollhead[];
extern int spl7();
extern void wakeup(), pollwakeup();
static unsigned long ub_ikbd_bytes;

void
ub_ikbd_put(b, n)
unsigned char *b;
int n;
{
	int s = spl7();

	ub_ikbd_bytes += n;
	if (ik_isopen) {
		while (n-- > 0) {
			if (ik_rdcount < ik_rdsize) {
				*ik_rdin++ = *b++;
				ik_rdcount++;
				if (ik_rdin == ik_rdend)
					ik_rdin = ik_rdbuf;
			} else {
				ik_lost++;
				b++;
			}
		}
		splx(s);
		wakeup((caddr_t)ik_rdbuf);
		pollwakeup(ikbd_pollhead, POLLIN);
		pollwakeup(ikbd_pollhead, POLLRDNORM);
		return;
	}
	if (ikbd_func)
		while (n-- > 0)
			(*ikbd_func)((int)*b++);
	splx(s);
}

/* UBIOC_HID: the keyboards and mice */
static int
ub_hidlist(arg)
caddr_t arg;
{
	static struct ub_hidinfo info[UB_NHID];
	int i;

	ub_memset((char *)info, 0, sizeof info);
	for (i = 0; i < UB_HID_MAX && i < UB_NHID; i++) {
		struct ub_hid *h = &ub_hid[i];

		if (h->dev == (struct usb_device *)0)
			continue;
		info[i].present = 1;
		info[i].kind = h->kind;
		info[i].devaddr = h->dev->devnum;
		info[i].polls = h->polls;
		info[i].reports = h->reports;
		info[i].ikbd_bytes = ub_ikbd_bytes;
	}
	return copyout((caddr_t)info, arg, sizeof info) ? EFAULT : 0;
}

/* a joystick's state as it is now */
static void
ub_joystate(n, st)
int n;
struct ub_joystate *st;
{
	int s = splhi();

	*st = ub_joy[n].state;
	splx(s);
}

/* UBIOC_JOYINFO: the joysticks */
static int
ub_joylist(arg)
caddr_t arg;
{
	static struct ub_joyinfo info[UB_NJOY];
	int i, k;

	ub_memset((char *)info, 0, sizeof info);
	for (i = 0; i < UB_NJOY; i++) {
		struct ub_joy *j = &ub_joy[i];
		struct usb_device *d = j->dev;

		if (d == (struct usb_device *)0)
			continue;
		info[i].present = 1;
		info[i].devaddr = d->devnum;
		info[i].vid = d->descriptor.idVendor;
		info[i].pid = d->descriptor.idProduct;
		info[i].naxes = j->layout.naxes;
		info[i].nhats = j->layout.nhats;
		info[i].nbuttons = j->layout.nbuttons;
		for (k = 0; k < j->layout.naxes; k++)
			info[i].axis_usage[k] = j->layout.axis[k].usage;
		ub_strcpy_n(info[i].prod, d->prod, sizeof info[i].prod);
		info[i].polls = j->polls;
		info[i].reports = j->state.reports;
	}
	return copyout((caddr_t)info, arg, sizeof info) ? EFAULT : 0;
}

/* UBIOC_IKBD: bytes as from the keyboard controller, for testing */
static int
ub_ikbd_ioctl(arg)
caddr_t arg;
{
	struct ub_ikbd k;

	if (copyin(arg, (caddr_t)&k, sizeof k))
		return EFAULT;
	if (k.n < 1 || k.n > sizeof k.b)
		return EINVAL;
	ub_ikbd_put(k.b, k.n);
	return 0;
}

/* the error of an old-style entry point goes to u.u_error */
static int
ub_err(r)
int r;
{
	if (r)
		UB_UERROR = r;
	return 0;
}

/* ARGSUSED */
int
ubioctl(dev, cmd, arg, mode)
dev_t dev;
int cmd, arg, mode;
{
	int r;

	switch (cmd) {
	case UBIOC_STATUS:
		UB_URVAL1 = ub_state | (ub_bus << 8);
		return 0;
	case UBIOC_START:
		ub_lock();
		ub_held = 0;
		r = 0;
		if (arg == UB_LIGHTNING || arg == UB_NETUSBEE)
			r = ub_setbus(arg);
		if (r == 0 && (r = ub_start()) == 0)
			ub_poll_hubs();
		ub_unlock();
		return ub_err(r);
	case UBIOC_STOP:
		ub_lock();
		ub_held = 1;
		ub_stop();
		ub_unlock();
		return 0;
	case UBIOC_POLL:
		if (ub_state != UB_RUNNING)
			return ub_err(ENXIO);
		ub_lock();
		ub_poll_hubs();
		ub_unlock();
		return 0;
	case UBIOC_WORK:
		return ub_err(ub_work());
	case UBIOC_DEVS:
		return ub_err(ub_devs((caddr_t)arg));
	case UBIOC_STOR:
		return ub_err(ub_storlist((caddr_t)arg));
	case UBIOC_HID:
		return ub_err(ub_hidlist((caddr_t)arg));
	case UBIOC_JOYINFO:
		return ub_err(ub_joylist((caddr_t)arg));
	case UBIOC_JOY: {
		struct ub_joystate st;

		if (!UB_ISJOY(dev))
			return ub_err(EINVAL);
		ub_joystate(UB_JOY(dev), &st);
		return ub_err(copyout((caddr_t)&st, (caddr_t)arg, sizeof st) ? EFAULT : 0);
	}
	case UBIOC_STATS: {
		struct ub_stats st;

		ub_lock();
		st = ub_stats;
		bzero((caddr_t)&ub_stats, sizeof ub_stats);
		ub_unlock();
		return ub_err(copyout((caddr_t)&st, (caddr_t)arg, sizeof st) ? EFAULT : 0);
	}
	case UBIOC_IKBD:
		if (drv_priv(UB_UCRED))
			return ub_err(EPERM);
		return ub_err(ub_ikbd_ioctl((caddr_t)arg));
	case UBIOC_RD:
		ub_lock();
		r = ub_rw((caddr_t)arg, 0);
		ub_unlock();
		return ub_err(r);
	case UBIOC_WR:
		if (drv_priv(UB_UCRED))
			return ub_err(EPERM);
		ub_lock();
		r = ub_rw((caddr_t)arg, 1);
		ub_unlock();
		return ub_err(r);
	}
	return ub_err(EINVAL);
}

/* ---- the storage units as disks ------------------------------------- */

/*
 * A request is done there and then, in the caller's process context,
 * through the class driver in chunks; the stack sleeps while the chip
 * works, which the caller may.  b_blkno counts 512-byte blocks whatever
 * the unit's block size; a request past the end is cut short, one
 * entirely past it transfers nothing.
 *
 * Where the data goes depends on the buffer.  A cache buffer's address
 * is the kernel's own.  A raw request's (B_PHYS, from physio) is the
 * calling process's: user space is its own address space on this
 * kernel (copyin reaches it with moves), so the transfer goes through
 * a kernel buffer and copyin/copyout, which work because physio calls
 * the strategy routine from that process, with the pages locked.
 * bp_mapin is no use for it: this kernel's maps page lists only
 * (B_PAGEIO) and panics on anything else, which is how ub 0.5 died.  A
 * page list (B_PAGEIO: paging to the stick) is mapped with bp_mapin.
 *
 * UB_TRACE prints each step to the console; the kernel replays its
 * message buffer into console.log at the next boot, which is how a
 * silent reset is placed.
 */
extern int copyin(), copyout(), bp_mapin(), bp_mapout();

/* #define UB_TRACE 1 */	/* each strategy/raw call to the console */
#ifdef UB_TRACE
#define TR(x)	cmn_err x
#else
#define TR(x)
#endif

static void
ub_fail(bp, err)
struct buf *bp;
int err;
{
	bp->b_error = err;
	bp->b_flags |= B_ERROR;
	bp->b_resid = bp->b_bcount;
	biodone(bp);
}

/* one piece of a request from or to where the buffer's data lives */
static int
ub_piece(s, bp, lba, chunk, addr, write)
struct ub_stor *s;
struct buf *bp;
unsigned long lba, chunk;
unsigned char *addr;
int write;
{
	unsigned long len = chunk * s->blocksize;

	if ((bp->b_flags & B_PHYS) == 0)
		return write ? ub_stor_write(s, lba, chunk, addr)
		    : ub_stor_read(s, lba, chunk, addr);
	if (write) {
		if (copyin((caddr_t)addr, ub_bounce, len))
			return -1;
		return ub_stor_write(s, lba, chunk, (unsigned char *)ub_bounce);
	}
	if (ub_stor_read(s, lba, chunk, (unsigned char *)ub_bounce) < 0)
		return -1;
	return copyout(ub_bounce, (caddr_t)addr, len) ? -1 : 0;
}

/* a small cache read through the read-ahead buffer: 1 when addr has
 * the data, 0 when it is still to be read.  With the stack locked. */
static int
ub_ahead(s, lba, n, addr)
struct ub_stor *s;
unsigned long lba, n;
unsigned char *addr;
{
	unsigned long bs = s->blocksize, want;
	int seq = ub_rans == s && ub_ranext == lba;

	if (ub_rabuf == (char *)0 || n * bs >= UB_RABYTES)
		return 0;
	ub_rans = s;
	ub_ranext = lba + n;
	if (ub_ras != s || ub_ragen != ub_stor_gen || lba < ub_ralba ||
	    lba + n > ub_ralba + ub_ran) {
		if (!seq)
			return 0;
		want = UB_RABYTES / bs;
		if (want > s->blocks - lba)
			want = s->blocks - lba;
		if (want < n)
			return 0;
		ub_ras = (struct ub_stor *)0;
		ub_ragen = ub_stor_gen;
		ub_stats.ra_fills++;
		if (ub_stor_read(s, lba, want, (unsigned char *)ub_rabuf) < 0)
			return 0;	/* perhaps a block not asked for */
		ub_ras = s;
		ub_ralba = lba;
		ub_ran = want;
	} else
		ub_stats.ra_hits++;
	bcopy(ub_rabuf + (lba - ub_ralba) * bs, (caddr_t)addr, n * bs);
	return 1;
}

void
ubstrategy(bp)
struct buf *bp;
{
	struct ub_stor *s;
	unsigned long bs, lba, n, done, chunk, max;
	unsigned char *addr;
	int write = (bp->b_flags & B_READ) == 0;
	int mapped = 0;

	TR((CE_CONT, "ub: strat bp %x dev %x flags %x blk %d cnt %d addr %x\n",
	    bp, bp->b_dev, bp->b_flags, bp->b_blkno, bp->b_bcount, bp->b_un.b_addr));
	bp->b_resid = bp->b_bcount;
	if ((s = ub_unit(bp->b_dev)) == (struct ub_stor *)0) {
		ub_fail(bp, ENXIO);
		return;
	}
	bs = s->blocksize;
	if (bs < DEV_BSIZE || bs % DEV_BSIZE != 0 || bp->b_bcount % bs != 0 ||
	    (bp->b_blkno * DEV_BSIZE) % bs != 0) {
		ub_fail(bp, EINVAL);
		return;
	}
	if ((bp->b_flags & B_PHYS) && bp->b_proc != (struct proc *)UB_UPROCP) {
		ub_fail(bp, EIO);	/* another process's pages: not reachable */
		return;
	}
	lba = bp->b_blkno / (bs / DEV_BSIZE);
	n = bp->b_bcount / bs;
	if (lba >= s->blocks) {
		biodone(bp);		/* at the end: nothing transferred */
		return;
	}
	if (lba + n > s->blocks)
		n = s->blocks - lba;
	if (bp->b_flags & B_PAGEIO) {
		bp_mapin(bp);
		mapped = 1;
	}
	addr = (unsigned char *)bp->b_un.b_addr;
	max = (bp->b_flags & B_PHYS) ? UB_BOUNCE / bs : UB_CHUNK / bs;
	ub_lock();
	done = 0;
	if (!write && (bp->b_flags & B_PHYS) == 0 && ub_ahead(s, lba, n, addr))
		done = n;
	for (; done < n; done += chunk) {
		chunk = n - done;
		if (chunk > max)
			chunk = max;
		if (ub_piece(s, bp, lba + done, chunk, addr, write) < 0)
			break;
		addr += chunk * bs;
	}
	ub_unlock();
	if (mapped)
		bp_mapout(bp);
	TR((CE_CONT, "ub: strat done %d of %d\n", done, n));
	bp->b_resid = bp->b_bcount - done * bs;
	if (done < n) {
		bp->b_error = EIO;
		bp->b_flags |= B_ERROR;
	}
	biodone(bp);
	TR((CE_CONT, "ub: biodone\n"));
}

/*
 * UBIOC_WORK, the daemon's loop body: the stack started if need be, the
 * hubs polled, then a wait (interruptible, so the daemon can be killed).
 * Half a second between hub polls; with a keyboard or a mouse on the bus
 * their interrupt pipes are tried instead: the poll itself sleeps a
 * tick for the USB frame (isp116x_poll_int), then UB_HID_TICKS more -
 * about 50 polls a second while reports come, and once UB_HID_QUIET
 * polls have brought none, UB_HID_IDLE ticks: some 10 a second, so an
 * idle TT spends next to nothing on its keyboard and mouse and the
 * first key or move brings the rate back.  The hubs every UB_HUB_EVERY
 * polls.  (The first daemon spun through each transfer: on the
 * NetUSBee, where every register access is a frozen-cache dance, that
 * was 60% of the CPU for a keyboard and a mouse doing nothing.)
 */
#define UB_HID_TICKS	1
#define UB_HID_QUIET	50
#define UB_HID_IDLE	(hertz / 10)
#define UB_HUB_EVERY	25

/*
 * Before each hub poll: the controller as the stack left it?  When it
 * has lost its setup (ub_hcd_lost: a power dip on the NetUSBee as a
 * device is plugged in), the stack goes down, every device gone for its
 * class driver, and the next UBIOC_WORK starts it again, which finds
 * whatever is plugged in now.  Until it comes back, each second.
 */
static int ub_lost;		/* losses of the controller in a row */
static int ub_refail;		/* restarts that failed since */

static int
ub_check_hcd()
{
	unsigned long ctl;

	if (!ub_hcd_lost(&ctl)) {
		ub_lost = 0;
		return 0;
	}
	if (ub_lost++ < 3)
		cmn_err(CE_NOTE, "ub0: the USB host controller lost its setup (HcControl %x); starting it again", ctl);
	ub_stop();
	return 1;
}

static int
ub_work()
{
	static int since_hubs, quiet;
	int r = 0, hid = 0;

	ub_lock();
	if (ub_held) {
		ub_unlock();
		return 0;
	}
	if (ub_state != UB_RUNNING)
		r = ub_start();
	if (r && ub_lost) {
		if (ub_refail++ == 0)
			cmn_err(CE_NOTE, "ub0: the USB host controller does not come back; trying each second");
		ub_unlock();
		delay(hertz);
		return 0;
	}
	if (r == 0 && ub_refail) {
		cmn_err(CE_NOTE, "ub0: the USB host controller is back");
		ub_refail = 0;
	}
	if (r == 0) {
		hid = ub_hid_present();
		if (!hid || ++since_hubs >= UB_HUB_EVERY) {
			since_hubs = 0;
			if (ub_check_hcd()) {
				ub_unlock();
				/* lost again and again: not at full speed */
				if (ub_lost > 3)
					delay(5 * hertz);
				return 0;
			}
			ub_poll_hubs();
		}
		if (hid) {
			if (ub_hid_poll() > 0)
				quiet = 0;
			else if (quiet <= UB_HID_QUIET)
				quiet++;
		}
	}
	ub_unlock();
	if (r)
		return r;
	delay(!hid ? hertz / 2 : quiet > UB_HID_QUIET ? UB_HID_IDLE : UB_HID_TICKS);
	return 0;
}

/*
 * The unit's size in 512-byte blocks, as the kernel may be told it:
 * physck and the block-special read multiply it by 512 in 32-bit
 * arithmetic, so more than 2 GB would come out negative and refuse
 * everything.  The raw and block devices reach the first 2 GB of a
 * bigger stick; the ioctls (UBIOC_RD/WR) reach all of it.
 */
#define UB_MAXBLOCKS	0x3fffffUL	/* 2 GB less a block */

static daddr_t
ub_nblocks(dev)
dev_t dev;
{
	struct ub_stor *s = ub_unit(dev);
	unsigned long n;

	if (s == (struct ub_stor *)0)
		return 0;
	n = s->blocks * (s->blocksize / DEV_BSIZE);
	return n > UB_MAXBLOCKS ? UB_MAXBLOCKS : n;
}

/* the raw device: the request is in u.u_base/u_count/u_offset (the
 * gateway put it there), physck keeps it inside the unit */
static void
ub_rawio(dev, rw)
dev_t dev;
int rw;
{
	if (ub_unit(dev) == (struct ub_stor *)0) {
		UB_UERROR = ENXIO;
		return;
	}
	TR((CE_CONT, "ub: raw %s dev %x base %x count %x off %x\n", rw == B_READ ? "read" : "write",
	    dev, *(long *)(u + 0x4ec), *(long *)(u + 0x4f0), *(long *)(u + 0x4f4)));
	if (physck(ub_nblocks(dev), rw))
		physio(ubstrategy, (struct buf *)0, dev, rw);
	TR((CE_CONT, "ub: raw back, error %d\n", UB_UERROR));
}

int
ubread(dev)
dev_t dev;
{
	if (UB_ISJOY(dev)) {
		/* the state, or as much of it as was asked for; never waits */
		struct ub_joystate st;
		int n = UB_UCOUNT;

		ub_joystate(UB_JOY(dev), &st);
		if (n > sizeof st)
			n = sizeof st;
		if (n > 0 && copyout((caddr_t)&st, UB_UBASE, n))
			UB_UERROR = EFAULT;
		else if (n > 0) {
			UB_UBASE += n;
			UB_UCOUNT -= n;
		}
		return 0;
	}
	ub_rawio(dev, B_READ);
	return 0;
}

int
ubwrite(dev)
dev_t dev;
{
	if (UB_ISJOY(dev)) {
		UB_UERROR = ENXIO;
		return 0;
	}
	ub_rawio(dev, B_WRITE);
	return 0;
}

int
ubprint(dev, str)
dev_t dev;
char *str;
{
	cmn_err(CE_NOTE, "usb%d: %s\n", UB_UNIT(dev), str);
	return 0;
}

/* for swap: the size in 512-byte blocks, -1 when the unit is not there */
int
ubsize(dev)
dev_t dev;
{
	daddr_t n = ub_nblocks(dev);

	return n ? (int)n : -1;
}

#ifdef UB_MODULE
/*
 * ub as a loadable module (sp1 dlm/).  The kernel keeps an empty ub
 * driver (master.d "ub", major 46, block and character, no entry
 * points), so cunix makes its rows and the boot sets them up as an
 * old-style driver's: the gateway (gen_copen .., gen_strategy ..) in
 * cdevsw and bdevsw, the entries it calls in shadowcsw and shadowbsw,
 * nulldev and nodev there.  Loading puts this driver's entries in the
 * two shadow rows; unloading puts the empty ones back.  It loads only
 * where a host controller answers (ubinit's probe), and unloads only
 * when nothing has a ub device open and the stack is down (`ubtool
 * stop`, or no daemon).  /etc/init.d/ub loads it before it starts the
 * daemon.  Built by driver-ub/mkmod.sh; the static driver is the same
 * file without UB_MODULE.
 */
#include <sys/conf.h>
#include "sys/moddefs.h"

extern int nulldev(), nodev();

static int ub_load(), ub_unload();
static struct cdevsw ub_csw_was;
static struct bdevsw ub_bsw_was;
static int ub_row = -1;
static unsigned char ub_uopen[UB_STOR_MAX];	/* a unit open, 1 << otyp */
static unsigned char ub_jopen[UB_NJOY];	/* a joystick's device open */
static int ub_ctlopen;		/* /dev/ub0 open (ub_open_count only grows:
				 * the kernel calls close at the last close) */

MOD_MISC_WRAPPER(ub, ub_load, ub_unload, "USB on the Lightning VME or the NetUSBee (ub)");

/* ubopen and ubclose, keeping what is open for unload: the kernel calls an
 * old-style driver's close at the last close of the device only */
static int
ub_mopen(dev, flag, otyp)
dev_t dev;
int flag, otyp;
{
	int unit = UB_UNIT(dev);

	(void) ubopen(dev, flag, otyp);
	if (UB_UERROR != 0)
		return 0;
	if (UB_MINOR(dev) == 0)
		ub_ctlopen = 1;
	else if (UB_ISJOY(dev))
		ub_jopen[UB_JOY(dev)] = 1;
	else if (unit >= 0 && unit < UB_STOR_MAX && otyp >= 0 && otyp < 8)
		ub_uopen[unit] |= 1 << otyp;
	return 0;
}

static int
ub_mclose(dev, flag, otyp)
dev_t dev;
int flag, otyp;
{
	int unit = UB_UNIT(dev);

	if (UB_MINOR(dev) == 0)
		ub_ctlopen = 0;
	else if (UB_ISJOY(dev))
		ub_jopen[UB_JOY(dev)] = 0;
	else if (unit >= 0 && unit < UB_STOR_MAX && otyp >= 0 && otyp < 8)
		ub_uopen[unit] &= ~(1 << otyp);
	return ubclose(dev, flag, otyp);
}

static int
ub_load()
{
	int r = (int)(unsigned char)MAJOR[46], s;

	/* the empty driver's rows; a static ub (its own entries there) or
	 * none at all: not this module's place */
	if (r >= cdevcnt || r >= bdevcnt || shadowcsw[r].d_open != nulldev ||
	    shadowcsw[r].d_ioctl != nodev)
		return EEXIST;
	(void) ubinit();
	if (ub_state == UB_NOCHIP)
		return ENXIO;
	ub_csw_was = shadowcsw[r];
	ub_bsw_was = shadowbsw[r];
	s = splhi();
	shadowcsw[r].d_open = ub_mopen;
	shadowcsw[r].d_close = ub_mclose;
	shadowcsw[r].d_read = ubread;
	shadowcsw[r].d_write = ubwrite;
	shadowcsw[r].d_ioctl = ubioctl;
	shadowbsw[r].d_open = ub_mopen;
	shadowbsw[r].d_close = ub_mclose;
	shadowbsw[r].d_strategy = (void (*)())ubstrategy;
	shadowbsw[r].d_print = ubprint;
	shadowbsw[r].d_size = ubsize;
	ub_row = r;
	splx(s);
	return 0;
}

static int
ub_unload()
{
	int i, s;

	if (ub_ctlopen || ub_state == UB_RUNNING)
		return EBUSY;
	for (i = 0; i < UB_STOR_MAX; i++)
		if (ub_uopen[i])
			return EBUSY;
	for (i = 0; i < UB_NJOY; i++)
		if (ub_jopen[i])
			return EBUSY;
	s = splhi();
	shadowcsw[ub_row] = ub_csw_was;
	shadowbsw[ub_row] = ub_bsw_was;
	splx(s);
	if (usb_dev != (struct usb_device *)0)
		kmem_free((caddr_t)usb_dev, sizeof(struct usb_device) * USB_MAX_DEVICE);
	if (usb_cfgbuf != (unsigned char *)0)
		kmem_free((caddr_t)usb_cfgbuf, USB_CONFIG_BUFFER_SIZE);
	if (ub_bounce != (char *)0)
		kmem_free((caddr_t)ub_bounce, UB_BOUNCE);
	if (ub_rabuf != (char *)0)
		kmem_free((caddr_t)ub_rabuf, UB_RABYTES);
	if (ub_padraw != (unsigned char *)0)
		kmem_free((caddr_t)ub_padraw, UB_PADRAW);
	return 0;
}
#endif	/* UB_MODULE */
