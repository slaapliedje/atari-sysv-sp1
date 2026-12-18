/*
 * ubjoy.h - USB joysticks and gamepads (HID report protocol) on the USB
 * stack in driver-ub: the report layout read from a device's HID report
 * descriptor (ubjoy.c), and the state a report decodes to (ubioc.h's
 * struct ub_joystate).
 */
#ifndef UBJOY_H
#define UBJOY_H
#include "ubioc.h"

struct ubj_field {
	unsigned short	bit;		/* first bit in the report */
	unsigned char	size;		/* bits, 1..32 */
	unsigned char	usage;		/* UB_JOY_U_* (ubioc.h) */
	long		lmin, lmax;	/* logical range */
};

struct ubj_layout {
	int		report_id;	/* 0: the reports carry no ID byte */
	int		nbytes;		/* a report's length, the ID byte counted */
	int		naxes, nhats, nbuttons;
	struct ubj_field axis[UB_JOY_AXES];
	struct ubj_field hat[UB_JOY_HATS];
	unsigned short	button[UB_JOY_BUTTONS];	/* each one bit, its place */
};

/* 0, or -1 when the descriptor names no joystick or gamepad */
int ubj_parse(unsigned char *d, int n, struct ubj_layout *l);
/* 1 when the report was this layout's and st was filled in */
int ubj_decode(struct ubj_layout *l, unsigned char *r, int n, struct ub_joystate *st);
#endif
