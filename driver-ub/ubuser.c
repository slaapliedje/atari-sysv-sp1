/*
 * ubuser - the USB stack in user space, on the Lightning VME (-l) or the
 * NetUSBee (-n): sets the host controller going, polls the hubs for a
 * while, lists what was found.
 *
 *   ubuser [-l|-n] [-h] [SECONDS]
 *
 * -h: then poll the first HID boot device's interrupt pipe for as long
 *     again, printing every report (the kernel's ubhid does this).
 * -r: then, for every HID interface of every device: the interface, its
 *     endpoints, the report descriptor in hex, and the reports its
 *     interrupt IN pipe gives for two seconds (joysticks and the like).
 */
#include "ub.h"
#include "usb.h"
#include "hub.h"
#include "usb_api.h"
#include "ubstor.h"
#include <stdarg.h>

void
ub_uprintf(char *fmt, ...)
{
	static char buf[512];
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vsprintf(buf, fmt, ap);
	va_end(ap);
	if (n > 0)
		write(1, buf, n);
}

long ub_hcd_init(void);
struct usb_device *ub_root_hub(void);

/* the kernel's ubhid probe + poll, flattened: one HID boot interface */
static void
hid_poll(secs)
int secs;
{
	struct usb_device *dev = NULL;
	struct usb_interface *iface;
	struct usb_endpoint_descriptor *ep = NULL;
	unsigned long pipe;
	unsigned char buf[8];
	long act, r, maxp;
	int i, j, ifnum = 0, polls = 0, reports = 0, errs = 0, naks = 0;

	for (i = 0; i < USB_MAX_DEVICE && !ep; i++) {
		if ((dev = usb_get_dev_index(i)) == NULL)
			continue;
		for (j = 0; j < dev->config.no_of_if && !ep; j++) {
			int k;
			iface = &dev->config.if_desc[j];
			if (iface->desc.bInterfaceClass != USB_CLASS_HID ||
			    iface->desc.bInterfaceSubClass != USB_SUB_HID_BOOT)
				continue;
			for (k = 0; k < iface->desc.bNumEndpoints; k++)
				if ((iface->ep_desc[k].bmAttributes & USB_ENDPOINT_XFERTYPE_MASK) == USB_ENDPOINT_XFER_INT &&
				    (iface->ep_desc[k].bEndpointAddress & USB_DIR_IN)) {
					ep = &iface->ep_desc[k];
					ifnum = j;
				}
		}
	}
	if (ep == NULL) {
		ub_uprintf("hid: no HID boot interface with an interrupt IN endpoint\n");
		return;
	}
	pipe = usb_rcvintpipe(dev, (long)(ep->bEndpointAddress & USB_ENDPOINT_NUMBER_MASK));
	maxp = usb_maxpacket(dev, pipe);
	ub_uprintf("hid: device %d interface %d protocol %d, endpoint %d, maxp %ld, every %d ms\n",
	    (int)dev->devnum, ifnum, iface->desc.bInterfaceProtocol,
	    ep->bEndpointAddress & USB_ENDPOINT_NUMBER_MASK, maxp, ep->bInterval);
	r = usb_set_protocol(dev, ifnum, 0);
	ub_uprintf("hid: set_protocol(boot) = %ld\n", r);
	r = usb_set_idle(dev, ifnum, 0, 0);
	ub_uprintf("hid: set_idle(0) = %ld\n", r);
	for (i = 0; i < secs * 100; i++) {
		polls++;
		act = 0;
		r = usb_bulk_msg(dev, pipe, buf, maxp > 8 ? 8 : maxp, &act, USB_CNTL_TIMEOUT, 0);
		if (r < 0) {
			if (dev->status & USB_ST_NAK_REC) naks++; else errs++;
			if (polls <= 5 || (errs <= 5 && !(dev->status & USB_ST_NAK_REC)))
				ub_uprintf("hid: poll %d: ret %ld status %lx act %ld\n", polls, r, dev->status, act);
		} else {
			reports++;
			ub_uprintf("hid: poll %d: ret %ld act %ld:", polls, r, act);
			for (j = 0; j < act && j < 8; j++)
				ub_uprintf(" %02x", buf[j]);
			ub_uprintf("\n");
		}
		mdelay(10);
	}
	ub_uprintf("hid: %d polls, %d reports, %d NAKs, %d other errors\n", polls, reports, naks, errs);
}

/* -r: every HID interface, its report descriptor and a few reports */
static void
hid_dump()
{
	static unsigned char rd[2048], rep[64];
	struct usb_device *dev;
	struct usb_interface *iface;
	struct usb_endpoint_descriptor *ep;
	unsigned long pipe;
	long r, act, maxp, len;
	int i, j, k, n, got;

	for (i = 0; i < USB_MAX_DEVICE; i++) {
		if ((dev = usb_get_dev_index(i)) == NULL)
			continue;
		for (j = 0; j < dev->config.no_of_if; j++) {
			iface = &dev->config.if_desc[j];
			if (iface->desc.bInterfaceClass != USB_CLASS_HID)
				continue;
			ub_uprintf("hid %04x:%04x dev %d interface %d: subclass %d protocol %d, %d endpoints\n",
			    dev->descriptor.idVendor, dev->descriptor.idProduct, (int)dev->devnum,
			    iface->desc.bInterfaceNumber, iface->desc.bInterfaceSubClass,
			    iface->desc.bInterfaceProtocol, iface->desc.bNumEndpoints);
			/* the HID descriptor (0x21) names the report descriptor's length */
			len = 0;
			r = usb_get_class_descriptor(dev, (long)iface->desc.bInterfaceNumber, 0x21, 0, rd, 9L);
			if (r >= 9 && rd[1] == 0x21)
				len = rd[7] | (rd[8] << 8);
			ub_uprintf("  HID descriptor: ret %ld, report descriptor %ld bytes\n", r, len);
			if (len <= 0 || len > sizeof rd)
				len = 512;
			r = usb_get_class_descriptor(dev, (long)iface->desc.bInterfaceNumber, 0x22, 0, rd, len);
			ub_uprintf("  report descriptor: ret %ld status %lx\n", r, dev->status);
			for (k = 0; k < r; k++)
				ub_uprintf("%s%02x", k % 16 ? " " : (k ? "\n  rd: " : "  rd: "), rd[k]);
			if (r > 0)
				ub_uprintf("\n");
			for (k = 0; k < iface->desc.bNumEndpoints; k++) {
				ep = &iface->ep_desc[k];
				ub_uprintf("  endpoint %02x attr %02x maxp %d interval %d\n", ep->bEndpointAddress,
				    ep->bmAttributes, ep->wMaxPacketSize, ep->bInterval);
				if ((ep->bmAttributes & USB_ENDPOINT_XFERTYPE_MASK) != USB_ENDPOINT_XFER_INT ||
				    !(ep->bEndpointAddress & USB_DIR_IN))
					continue;
				pipe = usb_rcvintpipe(dev, (long)(ep->bEndpointAddress & USB_ENDPOINT_NUMBER_MASK));
				maxp = usb_maxpacket(dev, pipe);
				if (maxp > sizeof rep)
					maxp = sizeof rep;
				for (n = 0, got = 0; n < 200 && got < 4; n++) {
					act = 0;
					r = usb_bulk_msg(dev, pipe, rep, maxp, &act, USB_CNTL_TIMEOUT, 0);
					if (r >= 0 && act > 0) {
						int m;
						got++;
						ub_uprintf("  report (%ld):", act);
						for (m = 0; m < act; m++)
							ub_uprintf(" %02x", rep[m]);
						ub_uprintf("\n");
					}
					mdelay(10);
				}
				if (!got)
					ub_uprintf("  no report in 2 s (last ret %ld status %lx)\n", r, dev->status);
			}
		}
	}
}

int
main(argc, argv)
int argc;
char **argv;
{
	int bus = UB_LIGHTNING, secs = 5, i, t, hid = 0, dump = 0;
	struct usb_device *d;

	for (i = 1; i < argc; i++) {
		if (strcmp(argv[i], "-n") == 0)
			bus = UB_NETUSBEE;
		else if (strcmp(argv[i], "-l") == 0)
			bus = UB_LIGHTNING;
		else if (strcmp(argv[i], "-h") == 0)
			hid = 1;
		else if (strcmp(argv[i], "-r") == 0)
			dump = 1;
		else
			secs = atoi(argv[i]);
	}
	if (ub_io_init(bus) < 0) {
		ub_uprintf("no ISP1160 on the %s\n", bus == UB_LIGHTNING ? "Lightning VME" : "NetUSBee");
		return 1;
	}
	ub_uprintf("ISP1160 on the %s, words %s\n", bus == UB_LIGHTNING ? "Lightning VME" : "NetUSBee",
	    ub_swap ? "swapped" : "as they come");
	usb_init();
	ub_stor_init();
	if (ub_hcd_init() < 0)
		return 1;
	for (t = 0; t < secs * 2; t++) {
		for (i = 0; i < USB_MAX_HUB; i++) {
			struct usb_hub_device *hub = usb_get_hub_index(i);
			if (hub)
				usb_hub_events(hub);
		}
		mdelay(500);
	}
	for (i = 0; i < USB_MAX_DEVICE; i++) {
		d = usb_get_dev_index(i);
		if (d == NULL)
			continue;
		ub_uprintf("dev %d: addr %d  %04x:%04x  class %d  \"%s\" \"%s\" \"%s\"%s\n", i, (int)d->devnum,
		    d->descriptor.idVendor, d->descriptor.idProduct, d->descriptor.bDeviceClass,
		    d->mf, d->prod, d->serial, d->maxchild ? " (hub)" : "");
	}
	for (i = 0; i < UB_STOR_MAX; i++) {
		static unsigned char sec[2048];
		struct ub_stor *s = &ub_stor[i];
		int k;

		if (s->dev == NULL || !s->ready)
			continue;
		if (ub_stor_read(s, 0L, 1L, sec) < 0) {
			ub_uprintf("read of block 0 failed (sense %02x %02x %02x)\n", s->sense[2], s->sense[12], s->sense[13]);
			continue;
		}
		ub_uprintf("block 0 of %s %s:", s->vendor, s->product);
		for (k = 0; k < 32; k++)
			ub_uprintf("%s%02x", k % 16 ? " " : "\n  ", sec[k]);
		ub_uprintf("\n  bytes 510-511: %02x %02x%s\n", sec[510], sec[511],
		    sec[510] == 0x55 && sec[511] == 0xaa ? " (boot signature)" : "");
		if (sec[510] == 0x55 && sec[511] == 0xaa) {
			for (k = 0; k < 4; k++) {
				unsigned char *p = sec + 446 + 16 * k;
				if (p[4])
					ub_uprintf("  partition %d: type %02x, start %lu, %lu blocks\n", k + 1, p[4],
					    (unsigned long)p[8] | ((unsigned long)p[9] << 8) | ((unsigned long)p[10] << 16) | ((unsigned long)p[11] << 24),
					    (unsigned long)p[12] | ((unsigned long)p[13] << 8) | ((unsigned long)p[14] << 16) | ((unsigned long)p[15] << 24));
			}
			if (sec[0] == 0xeb || sec[0] == 0xe9)
				ub_uprintf("  looks like a FAT boot sector: OEM \"%.8s\", %u bytes/sector, %u sectors/cluster\n",
				    sec + 3, sec[11] | (sec[12] << 8), sec[13]);
		}
	}
	if (hid)
		hid_poll(secs);
	if (dump)
		hid_dump();
	return 0;
}
