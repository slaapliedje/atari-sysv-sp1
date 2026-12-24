/* fuzz - random reads, writes, appends and truncations on a file, compared
 * all along with what memory says it should hold: fuzz FILE OPS SEED.
 * (Not with a file on UFS: ASV's leaves old data in the last block of a
 * file made shorter, and shows it when the file grows past it again.) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>

#define MAXF	(700L * 1024)
#define MAXIO	40000
static char wb[MAXIO], ra[MAXIO], mem[MAXF + MAXIO];
static unsigned long s;
static unsigned long rnd() { s = s * 1103515245 + 12345; return (s >> 8) & 0x7fffff; }

int main(argc, argv)
int argc; char **argv;
{
	int a, i, k, n, x, y, op;
	long size = 0, off, seq = 0;

	if (argc != 4) return 2;
	s = atol(argv[3]);
	a = open(argv[1], O_RDWR | O_CREAT | O_TRUNC, 0644);
	if (a < 0) { perror("open"); return 2; }
	for (i = 0; i < atoi(argv[2]); i++) {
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
			lseek(a, off, 0);
			x = write(a, wb, n);
			if (x != n) { printf("op %d: write %d at %ld: %d\n", i, n, off, x); perror(""); return 1; }
			memcpy(mem + off, wb, n);
			if (off + n > size) size = off + n;
			seq = off + n;
		} else if (op < 48) {
			off = size;
			size = size ? rnd() % size : 0;
			if (ftruncate(a, size) < 0) { perror("ftruncate"); return 1; }
			memset(mem + size, 0, off - size);
		} else {
			if (op >= 75) off = seq;	/* go on: sequential */
			lseek(a, off, 0);
			x = read(a, ra, n);
			y = off >= size ? 0 : size - off < n ? size - off : n;
			if (x != y || (x > 0 && memcmp(ra, mem + off, x))) {
				printf("op %d: read %d at %ld: %d bytes, should be %d\n", i, n, off, x, y);
				for (k = 0, op = 0; k < x && k < y; k++)
					if (ra[k] != mem[off + k] && op++ < 4)
						printf("  at %ld: %02x, should be %02x\n", off + k,
						    ra[k] & 255, mem[off + k] & 255);
				printf("  %d bytes differ, file size %ld\n", op, size);
				return 1;
			}
			seq = off + x;
		}
	}
	printf("%d operations, final size %ld: right\n", i, size);
	return 0;
}
