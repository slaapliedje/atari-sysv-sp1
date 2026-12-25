/*
 * vmeok: does something answer at these addresses?
 *
 *   vmeok ADDR...      exit 0 when a byte can be read at every ADDR (hex),
 *                      1 when one of them has nothing behind it
 *
 * For boot scripts that must know whether a card is in the VME slot before
 * a driver touches it.  Each address is read through /dev/mem in a child
 * process: /dev/mem refuses a page that would bus-error, and a bus error
 * that comes all the same ends only the child.
 *
 * Build: ASV_SYSROOT=... ../../rsync/asv-static-cc -O -o vmeok vmeok.c
 * Copyright 2026 Slaapliedje.  GNU General Public License version 2.
 */
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/mman.h>
#include <sys/wait.h>

int main(int argc, char **argv)
{
	int fd, i, st;

	if (argc < 2) {
		fprintf(stderr, "usage: vmeok ADDR...\n");
		return 2;
	}
	fd = open("/dev/mem", O_RDONLY);
	if (fd < 0) {
		perror("vmeok: /dev/mem");
		return 2;
	}
	for (i = 1; i < argc; i++) {
		unsigned long a = strtoul(argv[i], (char **)0, 16);
		pid_t pid = fork();

		if (pid == 0) {
			volatile unsigned char *p = (volatile unsigned char *)
				mmap((caddr_t)0, 0x1000, PROT_READ, MAP_SHARED, fd, (off_t)(a & ~0xFFFUL));
			volatile unsigned char x;

			if (p == (volatile unsigned char *)-1)
				_exit(1);
			x = p[a & 0xFFF];
			_exit(0);
		}
		if (pid < 0 || waitpid(pid, &st, 0) < 0 || st != 0)
			return 1;
	}
	return 0;
}
