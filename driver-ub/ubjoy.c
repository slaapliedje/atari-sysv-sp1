/*
 * ubjoy.c - a HID report descriptor read for what a joystick, gamepad or
 * throttle reports, and a report decoded with it.  No kernel in here:
 * ubhid.c uses it in the driver, ubuser and the PC test (joytest.c)
 * from user space.
 *
 * Taken from a descriptor: the Input items inside an application
 * collection of the Generic Desktop page with the usage Joystick (4),
 * Game Pad (5) or Multi-axis Controller (8).  There, X Y Z Rx Ry Rz
 * Slider Dial Wheel (Generic Desktop 0x30-0x38) and Rudder, Throttle,
 * Accelerator, Brake (Simulation 0xBA, 0xBB, 0xC4, 0xC5) are axes, the
 * Hat switch (0x39) a hat, one-bit items of the Button page buttons;
 * everything else is passed over (its bits counted).  When the device
 * numbers its reports, the first report with any of these is the one.
 *
 * An axis comes out as -32768..32767 over its logical range, a hat as
 * 0..7 (0 up, clockwise) or -1 when it is let go, the buttons as bits.
 */
#include "ubjoy.h"

#define PAGE_GD		0x01
#define PAGE_SIM	0x02
#define PAGE_BUTTON	0x09

#define NUSAGE		32

static long
item_signed(unsigned char *p, int size)
{
	switch (size) {
	case 1: return (signed char)p[0];
	case 2: return (short)(p[0] | (p[1] << 8));
	case 4: return (long)((unsigned long)p[0] | ((unsigned long)p[1] << 8) |
		    ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24));
	}
	return 0;
}

static unsigned long
item_unsigned(unsigned char *p, int size)
{
	switch (size) {
	case 1: return p[0];
	case 2: return p[0] | (p[1] << 8);
	case 4: return (unsigned long)p[0] | ((unsigned long)p[1] << 8) |
		    ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
	}
	return 0;
}

/* the axis a usage is, or 0 */
static int
axis_usage(unsigned long page, unsigned long usage)
{
	if (page == PAGE_GD && usage >= 0x30 && usage <= 0x38)
		return UB_JOY_U_X + (int)(usage - 0x30);
	if (page == PAGE_SIM)
		switch (usage) {
		case 0xba: return UB_JOY_U_RUDDER;
		case 0xbb: return UB_JOY_U_THROTTLE;
		case 0xc4: return UB_JOY_U_ACCEL;
		case 0xc5: return UB_JOY_U_BRAKE;
		}
	return 0;
}

int
ubj_parse(unsigned char *d, int n, struct ubj_layout *l)
{
	/* global items */
	unsigned long page = 0;
	long lmin = 0, lmax = 0;
	int rsize = 0, rcount = 0, rid = 0;
	/* local items */
	unsigned long usage[NUSAGE], umin = 0, umax = 0;
	int nusage = 0, have_range = 0;
	/* where we are */
	int depth = 0, joydepth = 0;	/* joydepth: the depth of our collection, 0 outside */
	int bit = 0;			/* in the report with the current ID */
	int taken = -1;			/* the report ID of the fields taken, -1 none yet */
	int i = 0, k;

	for (k = 0; k < sizeof *l; k++)
		((char *)l)[k] = 0;
	while (i < n) {
		int b = d[i], size = b & 3, type = (b >> 2) & 3, tag = b >> 4;
		unsigned char *p = d + i + 1;

		if (b == 0xfe) {		/* a long item: passed over */
			if (i + 2 >= n)
				break;
			i += 3 + d[i + 1];
			continue;
		}
		if (size == 3)
			size = 4;
		if (i + 1 + size > n)
			break;
		i += 1 + size;
		if (type == 1) {		/* global */
			switch (tag) {
			case 0: page = item_unsigned(p, size); break;
			case 1: lmin = item_signed(p, size); break;
			case 2: lmax = item_signed(p, size);
				/* 0..255 written in one byte and the like */
				if (lmax < lmin)
					lmax = (long)item_unsigned(p, size);
				break;
			case 7: rsize = (int)item_unsigned(p, size); break;
			case 8:
				rid = (int)item_unsigned(p, size);
				bit = 8;	/* the ID byte comes first */
				break;
			case 9: rcount = (int)item_unsigned(p, size); break;
			}
			continue;
		}
		if (type == 2) {		/* local */
			unsigned long v = item_unsigned(p, size);

			if (size == 4) {	/* the page in the upper half */
				if (tag == 0 && nusage < NUSAGE)
					usage[nusage++] = v;	/* kept whole, see below */
				continue;
			}
			switch (tag) {
			case 0:
				if (nusage < NUSAGE)
					usage[nusage++] = v;
				break;
			case 1: umin = v; have_range = 1; break;
			case 2: umax = v; have_range = 1; break;
			}
			continue;
		}
		if (type != 0)
			continue;
		/* main */
		switch (tag) {
		case 10:			/* Collection */
			depth++;
			if (!joydepth && item_unsigned(p, size) == 1 && page == PAGE_GD && nusage > 0 &&
			    (usage[0] == 4 || usage[0] == 5 || usage[0] == 8))
				joydepth = depth;
			break;
		case 12:			/* End Collection */
			if (depth == joydepth)
				joydepth = 0;
			if (depth > 0)
				depth--;
			break;
		case 8: {			/* Input */
			unsigned long flags = item_unsigned(p, size);
			int ours = joydepth && !(flags & 1) && rsize >= 1 && rsize <= 32 &&
			    (taken < 0 || taken == rid);
			int c;

			for (c = 0; c < rcount; c++, bit += rsize) {
				unsigned long pg = page, u;
				int a;

				if (!ours)
					continue;
				if (c < nusage)
					u = usage[c];
				else if (have_range)
					u = umin + (c - nusage) <= umax ? umin + (c - nusage) : umax;
				else if (nusage > 0)
					u = usage[nusage - 1];
				else
					continue;
				if (u > 0xffff) {	/* a usage with its own page */
					pg = u >> 16;
					u &= 0xffff;
				}
				if (pg == PAGE_BUTTON && rsize == 1 && u >= 1) {
					if (l->nbuttons < UB_JOY_BUTTONS) {
						l->button[l->nbuttons++] = bit;
						taken = rid;
					}
				} else if (pg == PAGE_GD && u == 0x39) {
					if (l->nhats < UB_JOY_HATS) {
						struct ubj_field *f = &l->hat[l->nhats++];
						f->bit = bit; f->size = rsize; f->usage = UB_JOY_U_HAT;
						f->lmin = lmin; f->lmax = lmax;
						taken = rid;
					}
				} else if ((a = axis_usage(pg, u)) != 0 && lmax > lmin) {
					if (l->naxes < UB_JOY_AXES) {
						struct ubj_field *f = &l->axis[l->naxes++];
						f->bit = bit; f->size = rsize; f->usage = a;
						f->lmin = lmin; f->lmax = lmax;
						taken = rid;
					}
				}
			}
			if (taken == rid && bit > l->nbytes * 8)
				l->nbytes = (bit + 7) / 8;
			break;
		}
		case 9: case 11:		/* Output, Feature: other reports */
			break;
		}
		nusage = 0;
		have_range = 0;
		umin = umax = 0;
	}
	if (taken < 0 || l->naxes + l->nhats + l->nbuttons == 0)
		return -1;
	l->report_id = taken;
	/* the report's whole length: what follows our fields under the same ID
	 * was counted as it came; an ID byte alone is not a report */
	return 0;
}

/* size bits from bit on, low bits first */
static unsigned long
bits(unsigned char *r, int n, int bit, int size)
{
	unsigned long v = 0;
	int i;

	for (i = 0; i < size; i++, bit++)
		if (bit / 8 < n && (r[bit / 8] >> (bit & 7)) & 1)
			v |= 1UL << i;
	return v;
}

static long
field(struct ubj_field *f, unsigned char *r, int n)
{
	unsigned long v = bits(r, n, f->bit, f->size);

	if (f->lmin < 0 && f->size < 32 && (v >> (f->size - 1)) & 1)
		v |= ~0UL << f->size;		/* a signed field */
	return (long)v;
}

int
ubj_decode(struct ubj_layout *l, unsigned char *r, int n, struct ub_joystate *st)
{
	int i;

	if (n < 1 || (l->report_id && r[0] != l->report_id))
		return 0;
	st->naxes = l->naxes;
	st->nhats = l->nhats;
	st->nbuttons = l->nbuttons;
	for (i = 0; i < l->naxes; i++) {
		struct ubj_field *f = &l->axis[i];
		long v = field(f, r, n);
		unsigned long range = (unsigned long)(f->lmax - f->lmin), pos;

		if (v < f->lmin) v = f->lmin;
		if (v > f->lmax) v = f->lmax;
		pos = (unsigned long)(v - f->lmin);
		while (range > 0xffff) {	/* keep the product in 32 bits */
			range >>= 1;
			pos >>= 1;
		}
		st->axis[i] = (short)((long)(pos * 65535UL / range) - 32768L);
	}
	for (i = 0; i < l->nhats; i++) {
		struct ubj_field *f = &l->hat[i];
		long v = field(f, r, n), steps = f->lmax - f->lmin + 1;

		if (v < f->lmin || v > f->lmax || steps < 1)
			st->hat[i] = -1;
		else
			st->hat[i] = (signed char)((v - f->lmin) * 8 / steps);
	}
	st->buttons[0] = st->buttons[1] = 0;
	for (i = 0; i < l->nbuttons; i++)
		if (bits(r, n, (int)l->button[i], 1))
			st->buttons[i >> 5] |= 1UL << (i & 31);
	return 1;
}
