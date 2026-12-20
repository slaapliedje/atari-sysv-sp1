/*
 * mount for pcfs - installed as /usr/lib/fs/pcfs/mount and
 * /etc/fs/pcfs/mount, run by mount -F pcfs:
 *
 *	mount -F pcfs [-r] [-o rw,force,part=N] special mountpoint
 *
 * Read-only unless -o rw is given (-r wins over it). part=N picks the
 * Nth FAT partition of a whole disk (default 1). The mount is recorded
 * in /etc/mnttab, as the stock mount commands do.
 */
#include <sys/types.h>
#include <sys/mount.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <errno.h>

struct pcfs_args {
	int	part;
	long	tzoff;	/* seconds west of GMT, now (FAT times are local) */
	int	flags;	/* 1: write though not cleanly unmounted */
};

/* <time.h> declares these only for non-ANSI compiles */
extern long timezone, altzone;

static char *prog = "mount";

static void
usage(void)
{
	fprintf(stderr, "Usage: mount -F pcfs [-r] [-o rw,force,part=N] special mountpoint\n");
	exit(2);
}

int
main(int argc, char **argv)
{
	struct pcfs_args args;
	char opts[64], *o, *p, *special, *dir;
	FILE *f;
	int i, rw = 0, ro = 0;

	args.part = 1;
	args.flags = 0;
	{
		time_t now = time(NULL);
		struct tm *tm;

		tzset();
		tm = localtime(&now);
		args.tzoff = tm->tm_isdst ? altzone : timezone;
	}
	for (i = 1; i < argc && argv[i][0] == '-'; i++) {
		if (strcmp(argv[i], "-r") == 0) {
			ro = 1;
			continue;
		}
		if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
			for (o = strtok(argv[++i], ","); o; o = strtok(NULL, ",")) {
				if (strcmp(o, "ro") == 0) {
					rw = 0;
					continue;
				}
				if (strcmp(o, "rw") == 0) {
					rw = 1;
					continue;
				}
				if (strcmp(o, "force") == 0) {
					args.flags |= 1;	/* PCFS_FORCE */
					continue;
				}
				if (strncmp(o, "part=", 5) == 0) {
					args.part = (int)strtol(o + 5, &p, 10);
					if (*p || args.part < 1) {
						fprintf(stderr, "%s: bad partition %s\n", prog, o + 5);
						exit(2);
					}
					continue;
				}
				fprintf(stderr, "%s: pcfs option %s not known (ro, rw, force, part=N)\n",
				    prog, o);
				exit(2);
			}
			continue;
		}
		usage();
	}
	if (argc - i != 2)
		usage();
	special = argv[i];
	dir = argv[i + 1];
	if (ro)
		rw = 0;
	if (mount(special, dir, (rw ? 0 : MS_RDONLY) | MS_DATA, "pcfs", (char *)&args,
	    sizeof args) < 0) {
		int e = errno;

		fprintf(stderr, "%s: %s on %s: ", prog, special, dir);
		switch (e) {
		case ENXIO:
			fprintf(stderr, "no FAT partition %d there\n", args.part);
			break;
		case EINVAL:
			fprintf(stderr, "not a FAT filesystem (or pcfs is not in the kernel)\n");
			break;
		case EBUSY:
			fprintf(stderr, "already mounted, or the mount point is busy\n");
			break;
		case EFBIG:
			fprintf(stderr, "the partition is larger than 64 GB\n");
			break;
		case EROFS:
		case EACCES:
			fprintf(stderr, "the disk cannot be written; mount it without -o rw\n");
			break;
		case EBADMSG:
			fprintf(stderr, "the volume was not unmounted cleanly: check it (on a PC, or\n"
			    "under TOS), mount it read-only, or add -o force to write anyway\n");
			break;
		case ENOTBLK:
			fprintf(stderr, "not a block device (use /dev/dsk/...)\n");
			break;
		default:
			fprintf(stderr, "%s\n", strerror(e));
		}
		exit(1);
	}
	if ((f = fopen("/etc/mnttab", "a")) != NULL) {
		if (args.part == 1)
			strcpy(opts, rw ? "rw" : "ro");
		else
			sprintf(opts, "%s,part=%d", rw ? "rw" : "ro", args.part);
		fprintf(f, "%s\t%s\tpcfs\t%s\t%ld\n", special, dir, opts, (long)time(NULL));
		fclose(f);
	}
	return 0;
}
