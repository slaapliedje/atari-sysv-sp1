/*
 * md.h - what the md driver (MD/Net on a SidecarTridge Multi-device) and
 * its programs share.
 */
#ifndef MD_H
#define MD_H

#define MDIOC_STATS	(('M' << 8) | 1)	/* I_STR: struct md_stats */

struct md_stats {
	unsigned long	ipackets, ierrors, opackets, oerrors;
	unsigned long	nomem;		/* no buffer for a received frame */
	unsigned long	resync;		/* ring sequence jumped: skipped to newest */
	unsigned long	rehello;	/* the cartridge restarted: greeted again */
	unsigned long	reack;		/* ack sent again for a stalled ring */
	unsigned long	txnoack;	/* a sent frame's commit was not echoed */
	unsigned long	txdead;		/* frames dropped: no cartridge or queue full */
	unsigned long	polls;
	unsigned long	status;		/* 0 boot 1 connecting 2 up 3 failed */
	unsigned long	caps;
	unsigned long	ring;		/* 1: the 8-frame ring, 0: single window */
	unsigned long	present;	/* the magic is there */
	unsigned char	mac[6];
	unsigned char	ip[4], mask[4], gw[4], dns[4];
};

#endif
