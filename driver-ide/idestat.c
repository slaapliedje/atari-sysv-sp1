/*
 * idestat - what the ide driver found: idestat [unit]
 * The drive, its size, its System V slices if it has a label, and how
 * much has been read and written since the driver loaded.
 */
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>
#include "ide.h"

static char *tags[] = { "", "boot", "root", "swap", "usr", "var", "stand", "whole disk", "home", "overlap" };

static int
one(unit, quiet)
int unit, quiet;
{
	char dev[32];
	struct ide_info inf;
	int fd, i;

	sprintf(dev, "/dev/rdsk/ide%dsf", unit);
	if ((fd = open(dev, O_RDONLY)) < 0) {
		if (!quiet)
			fprintf(stderr, "idestat: %s: %s\n", dev, errno == ENXIO ?
			    "no such drive (or the ide module is not loaded)" : strerror(errno));
		return -1;
	}
	if (ioctl(fd, IDEIOC_INFO, &inf) < 0) {	/* the kernel's empty driver: no module */
		if (!quiet)
			fprintf(stderr, "idestat: %s: the ide module is not loaded\n", dev);
		close(fd);
		return -1;
	}
	close(fd);
	printf("ide%d: %s, %lu MB (%lu sectors), %s\n", unit, inf.model, inf.blocks >> 11,
	    inf.blocks, inf.lba ? "LBA" : "CHS");
	if (!inf.lba)
		printf("      %u cylinders, %u heads, %u sectors a track\n", inf.cyls, inf.heads, inf.secs);
	if (!inf.labelled)
		printf("      no System V label: /dev/dsk/ide%dsf (the whole disk) only\n", unit);
	else {
		printf("      System V label in the UNX partition at sector %lu\n", inf.unx);
		for (i = 0; i < 16; i++)
			if (inf.size[i] > 0)
				printf("      ide%ds%x  start %9ld  %8ld sectors  %5ld MB  %s\n", unit, i,
				    inf.start[i], inf.size[i], inf.size[i] >> 11,
				    inf.tag[i] < 10 ? tags[inf.tag[i]] : "");
	}
	printf("      read %lu sectors, written %lu, %lu failed requests\n", inf.nread, inf.nwritten, inf.nerr);
	return 0;
}

int
main(argc, argv)
int argc;
char **argv;
{
	int n = 0;

	if (argc > 1)
		return one(atoi(argv[1]), 0) < 0;
	n += one(0, 1) == 0;
	n += one(1, 1) == 0;
	if (n == 0) {
		fprintf(stderr, "idestat: no IDE drive (or the ide module is not loaded)\n");
		return 1;
	}
	return 0;
}
