/*
 * ubioc.h - /dev/ub0, the USB driver's control device (ub.c): what the
 * user side (ubtool, ubd) asks of it.
 */
#ifndef UBIOC_H
#define UBIOC_H
#define UBIOC		('U' << 8)
#define UBIOC_START	(UBIOC | 1)	/* set the stack going (idempotent), then poll */
#define UBIOC_POLL	(UBIOC | 2)	/* hub events: new and gone devices */
#define UBIOC_DEVS	(UBIOC | 3)	/* arg: struct ub_devinfo[UB_NDEV] */
#define UBIOC_STOR	(UBIOC | 4)	/* arg: struct ub_storinfo[UB_NSTOR] */
#define UBIOC_RD	(UBIOC | 5)	/* arg: struct ub_rw, blocks in */
#define UBIOC_WR	(UBIOC | 6)	/* arg: struct ub_rw, blocks out (root) */
#define UBIOC_STATUS	(UBIOC | 7)	/* returns ub_state */
#define UBIOC_WORK	(UBIOC | 8)	/* the daemon: serve disk requests, poll, wait */
#define UBIOC_HID	(UBIOC | 9)	/* arg: struct ub_hidinfo[UB_NHID] */
#define UBIOC_IKBD	(UBIOC | 10)	/* arg: struct ub_ikbd, bytes as from the IKBD (root) */
#define UBIOC_STOP	(UBIOC | 11)	/* the stack down (the daemon brings it up again) */
#define UBIOC_JOY	(UBIOC | 12)	/* on /dev/joyN; arg: struct ub_joystate, as it is now */
#define UBIOC_JOYINFO	(UBIOC | 13)	/* arg: struct ub_joyinfo[UB_NJOY] */
#define UBIOC_STATS	(UBIOC | 14)	/* arg: struct ub_stats, since the last call; clears them */

/* UBIOC_START's arg: the bus to use, 0 = the one found at boot (the
 * Lightning VME first); UBIOC_STATUS returns ub_state | bus << 8 */
#define UB_BUS_LIGHTNING	1
#define UB_BUS_NETUSBEE		2

#define UB_NDEV		32		/* USB_MAX_DEVICE */
#define UB_NSTOR	4		/* UB_STOR_MAX */
#define UB_NHID		4		/* UB_HID_MAX */
#define UB_RWMAX	(64 * 1024)	/* bytes per UBIOC_RD/WR */

struct ub_devinfo {
	int		present, addr, hub, vid, pid, class;
	char		mf[32], prod[32], serial[32];
};

struct ub_storinfo {
	int		present, ready, removable, devaddr;
	unsigned long	blocks, blocksize;
	char		vendor[9], product[17], rev[5];
};

struct ub_rw {
	int		unit;		/* index into UBIOC_STOR's list */
	unsigned long	lba, n;		/* blocks */
	char		*buf;		/* n * blocksize bytes */
};

/* where bulk transfers spend their time; the t_ in USB frames (1 ms) */
struct ub_stats {
	unsigned long	cmds, jobs, bytes;	/* disk commands, chip jobs */
	unsigned long	resends, naps;		/* jobs sent again; of these after a nap */
	unsigned long	polls;			/* looks at the chip while waiting */
	unsigned long	t_send, t_nap, t_wait, t_copy;
	unsigned long	ra_fills, ra_hits;	/* read-ahead: commands, requests served */
};

struct ub_hidinfo {
	int		present, kind, devaddr;	/* kind: 1 keyboard, 2 mouse */
	unsigned long	polls, reports;
	unsigned long	ikbd_bytes;	/* all the bytes given to the ikbd driver so far */
};

struct ub_ikbd {
	int		n;
	unsigned char	b[16];
};

/*
 * Joysticks, gamepads, throttles: /dev/joyN (minor 32 + N), in the order
 * they were found.  A read gives a struct ub_joystate (or its beginning),
 * the state as it is now, and never waits; UBIOC_JOY gives the same.
 * reports counts what came from the device: unchanged, nothing moved.
 * Axes are -32768..32767 over the device's range (a throttle at rest is
 * at one end, not 0), a hat 0..7 from up clockwise or -1 let go, button
 * N (from 0) is bit N & 31 of buttons[N >> 5].
 */
#define UB_NJOY		4
#define UB_JOY_AXES	16
#define UB_JOY_HATS	4
#define UB_JOY_BUTTONS	64

struct ub_joystate {
	int		present;
	int		naxes, nhats, nbuttons;
	unsigned long	reports;
	short		axis[UB_JOY_AXES];
	signed char	hat[UB_JOY_HATS];
	unsigned long	buttons[2];
};

/* what an axis is, by the device's own account */
#define UB_JOY_U_X		1
#define UB_JOY_U_Y		2
#define UB_JOY_U_Z		3
#define UB_JOY_U_RX		4
#define UB_JOY_U_RY		5
#define UB_JOY_U_RZ		6	/* a stick's twist, mostly */
#define UB_JOY_U_SLIDER		7
#define UB_JOY_U_DIAL		8
#define UB_JOY_U_WHEEL		9
#define UB_JOY_U_RUDDER		10
#define UB_JOY_U_THROTTLE	11
#define UB_JOY_U_ACCEL		12
#define UB_JOY_U_BRAKE		13
#define UB_JOY_U_HAT		14

struct ub_joyinfo {
	int		present, devaddr, vid, pid;
	int		naxes, nhats, nbuttons;
	unsigned char	axis_usage[UB_JOY_AXES];	/* UB_JOY_U_* */
	char		prod[32];
	unsigned long	polls, reports;
};

/* ub_state */
#define UB_NOCHIP	0
#define UB_CHIP		1		/* the host controller answers */
#define UB_RUNNING	2		/* the stack is up */
#endif
