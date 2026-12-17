/* ide.h - what idestat asks the ide driver (driver-ide/ide.c) */
#define IDEIOC_INFO	(('I' << 8) | 1)

struct ide_info {
	char	model[41];
	unsigned long blocks;		/* 512-byte sectors */
	int	lba;			/* 0: the drive is addressed by CHS */
	unsigned int cyls, heads, secs;
	int	labelled;		/* it has a System V label */
	unsigned long unx;		/* where its UNX partition starts */
	long	start[16], size[16];	/* the label's slices */
	unsigned short tag[16];
	unsigned long nread, nwritten, nerr;	/* sectors, failed requests */
};
