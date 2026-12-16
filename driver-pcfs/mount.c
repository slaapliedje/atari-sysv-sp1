/*
 * mount for pcfs - installed as /usr/lib/fs/pcfs/mount and
 * /etc/fs/pcfs/mount, run by mount -F pcfs:
 *
 *	mount -F pcfs [-r] [-o part=N[,ro]] special mountpoint
 *
 * pcfs is read-only, so -r and ro are accepted and implied. part=N picks
 * the Nth FAT partition of a whole disk (default 1). The mount is recorded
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
};

/* <time.h> declares these only for non-ANSI compiles */
extern long timezone, altzone;

static char *prog = "mount";

static void
usage(void)
{
	fprintf(stderr, "Usage: mount -F pcfs [-r] [-o part=N] special mountpoint\n");
	exit(2);
}

int
main(int argc, char **argv)
{
	struct pcfs_args args;
	char opts[64], *o, *p, *special, *dir;
	FILE *f;
	int i;

	args.part = 1;
	{
		time_t now = time(NULL);
		struct tm *tm;

		tzset();
		tm = localtime(&now);
		args.tzoff = tm->tm_isdst ? altzone : timezone;
	}
	for (i = 1; i < argc && argv[i][0] == '-'; i++) {
		if (strcmp(argv[i], "-r") == 0)
			continue;
		if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
			for (o = strtok(argv[++i], ","); o; o = strtok(NULL, ",")) {
				if (strcmp(o, "ro") == 0)
					continue;
				if (strncmp(o, "part=", 5) == 0) {
					args.part = (int)strtol(o + 5, &p, 10);
					if (*p || args.part < 1) {
						fprintf(stderr, "%s: bad partition %s\n", prog, o + 5);
						exit(2);
					}
					continue;
				}
				fprintf(stderr, "%s: pcfs option %s not known (read-only; part=N)\n",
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
	if (mount(special, dir, MS_RDONLY | MS_DATA, "pcfs", (char *)&args,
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
			strcpy(opts, "ro");
		else
			sprintf(opts, "ro,part=%d", args.part);
		fprintf(f, "%s\t%s\tpcfs\t%s\t%ld\n", special, dir, opts, (long)time(NULL));
		fclose(f);
	}
	return 0;
}
