/*
 * ubhid.h - USB HID keyboards, mice and joysticks on the USB stack in
 * driver-ub (ubhid.c): what ub.c needs of them.
 */
#ifndef UBHID_H
#define UBHID_H
#include "ubjoy.h"
#define UB_HID_MAX	4

#define UB_HID_KBD	1		/* boot-protocol keyboard */
#define UB_HID_MOUSE	2		/* boot-protocol mouse */

struct ub_hid {
	struct usb_device *dev;		/* 0: free */
	int		ifnum, kind;
	unsigned long	pipe;		/* the interrupt IN pipe */
	int		maxp;
	unsigned char	old[8];		/* the previous report */
	unsigned char	leds;		/* keyboard: the LED report sent */
	unsigned long	polls, reports;	/* statistics */
};

extern struct ub_hid ub_hid[UB_HID_MAX];

/* a joystick, gamepad or throttle: /dev/joyN is ub_joy[N] */
struct ub_joy {
	struct usb_device *dev;		/* 0: free */
	int		ifnum;
	unsigned long	pipe;		/* the interrupt IN pipe */
	int		len;		/* bytes asked for per poll */
	struct ubj_layout layout;
	struct ub_joystate state;	/* the last report, decoded */
	unsigned long	polls;
};

extern struct ub_joy ub_joy[UB_NJOY];

long ub_hid_init();
int ub_hid_present();
int ub_hid_poll();		/* the reports that came */
void ub_ikbd_put();		/* (unsigned char *bytes, int n): ub.c */
#endif
