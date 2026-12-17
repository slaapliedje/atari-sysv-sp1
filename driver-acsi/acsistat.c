/*
 * acsistat - what the acsi driver found: acsistat [target]
 * Each disk on the ACSI port, its size, its System V slices if it has a
 * label, and how much has been read and written since the driver loaded.
 */
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>
#include "acsi.h"

static char *tags[] = { "", "boot", "root", "swap", "usr", "var", "stand", "whole disk", "home", "overlap" };

static int
one(unit, quiet)
int unit, quiet;
{
	char dev[32];
	struct acsi_info inf;
	int fd, i;

	sprintf(dev, "/dev/rdsk/acsi%dsf", unit);
	if ((fd = open(dev, O_RDONLY)) < 0) {
		if (!quiet)
			fprintf(stderr, "acsistat: %s: %s\n", dev, errno == ENXIO ?
			    "no such disk (or the acsi module is not loaded)" : strerror(errno));
		return -1;
	}
	if (ioctl(fd, ACSIIOC_INFO, &inf) < 0) {	/* the kernel's empty driver: no module */
		if (!quiet)
			fprintf(stderr, "acsistat: %s: the acsi module is not loaded\n", dev);
		close(fd);
		return -1;
	}
	close(fd);
	if (inf.sized)
		printf("acsi%d: disk, %lu MB (%lu sectors)\n", unit, inf.blocks >> 11, inf.blocks);
	else
		printf("acsi%d: disk, size not known (no partition table): its first 2 GB are offered\n", unit);
	if (!inf.labelled)
		printf("      no System V label: /dev/dsk/acsi%dsf (the whole disk) only\n", unit);
	else {
		printf("      System V label in the UNX partition at sector %lu\n", inf.unx);
		for (i = 0; i < 16; i++)
			if (inf.size[i] > 0)
				printf("      acsi%ds%x  start %9ld  %8ld sectors  %5ld MB  %s\n", unit, i,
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
	int n = 0, i;

	if (argc > 1)
		return one(atoi(argv[1]), 0) < 0;
	for (i = 0; i < 8; i++)
		n += one(i, 1) == 0;
	if (n == 0) {
		fprintf(stderr, "acsistat: no ACSI disk (or the acsi module is not loaded)\n");
		return 1;
	}
	return 0;
}
