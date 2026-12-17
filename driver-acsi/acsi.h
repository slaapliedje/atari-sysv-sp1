/* acsi.h - what acsistat asks the acsi driver (driver-acsi/acsi.c) */
#define ACSIIOC_INFO	(('A' << 8) | 1)

struct acsi_info {
	unsigned long blocks;		/* 512-byte sectors */
	int	sized;			/* 0: no partition table, the size is not known */
	int	labelled;		/* it has a System V label */
	unsigned long unx;		/* where its UNX partition starts */
	long	start[16], size[16];	/* the label's slices */
	unsigned short tag[16];
	unsigned long nread, nwritten, nerr;	/* sectors, failed commands */
};
