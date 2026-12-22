/* fuzz - the same random reads, writes, appends and truncations on two
 * files, compared all along: fuzz FILE-ON-FAT FILE-ON-UFS OPS SEED */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>

#define MAXF	(700L * 1024)
#define MAXIO	40000
static char wb[MAXIO], ra[MAXIO], rb[MAXIO];
static unsigned long s;
static unsigned long rnd() { s = s * 1103515245 + 12345; return (s >> 8) & 0x7fffff; }

int main(argc, argv)
int argc; char **argv;
{
	int a, b, i, k, n, x, y, op;
	long size = 0, off;

	if (argc != 5) return 2;
	s = atol(argv[4]);
	a = open(argv[1], O_RDWR | O_CREAT | O_TRUNC, 0644);
	b = open(argv[2], O_RDWR | O_CREAT | O_TRUNC, 0644);
	if (a < 0 || b < 0) { perror("open"); return 2; }
	for (i = 0; i < atoi(argv[3]); i++) {
		op = rnd() % 100;
		switch (rnd() % 4) {		/* small, block-sized, large */
		case 0: n = 1 + rnd() % 600; break;
		case 1: n = 512 * (1 + rnd() % 40); break;
		default: n = 1 + rnd() % MAXIO; break;
		}
		off = size ? rnd() % (size + 1) : 0;
		if (rnd() & 1) off &= ~511L;
		if (op < 45) {			/* write, some past the end */
			if (op < 5) off = size + rnd() % 9000;
			if (op >= 5 && op < 15) off = size;
			if (off + n > MAXF) continue;
			for (k = 0; k < n; k++) wb[k] = rnd() >> 3;
			lseek(a, off, 0); lseek(b, off, 0);
			x = write(a, wb, n); y = write(b, wb, n);
			if (x != n || y != n) { printf("op %d: write %d at %ld: %d %d\n", i, n, off, x, y); perror(""); return 1; }
			if (off + n > size) size = off + n;
		} else if (op < 48) {
			size = size ? rnd() % size : 0;
			if (ftruncate(a, size) < 0 || ftruncate(b, size) < 0) { perror("ftruncate"); return 1; }
		} else {
			if (op >= 75) off = lseek(a, 0L, 1);	/* go on: sequential */
			lseek(a, off, 0); lseek(b, off, 0);
			x = read(a, ra, n); y = read(b, rb, n);
			if (x != y || (x > 0 && memcmp(ra, rb, x))) { printf("op %d: read %d at %ld differs (%d %d)\n", i, n, off, x, y); return 1; }
		}
	}
	printf("%d operations, final size %ld: same\n", i, size);
	return 0;
}
