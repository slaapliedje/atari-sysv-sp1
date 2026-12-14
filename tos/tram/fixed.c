/*
 * fixed.c - the 68030's share of the rows: exactly mandel.tas's
 * arithmetic (8.24 fixed point, squares and cross product of absolute
 * values through a 64-bit unsigned multiply, escape at x2 + y2 >= 4), so
 * the 68030 and the transputers draw the same picture.
 *
 * Built for the 68020 and up (its 32x32->64 multiply); tmandel only calls
 * it when the _CPU cookie says so.
 */
#include "fixed.h"

static unsigned long sq(unsigned long a, unsigned long b)
{
	return (unsigned long)(((unsigned long long)a * b) >> 24);
}

/* n pixels from (cx, cy) in steps of dx, into out[] */
void fx_pixels(long cx, long cy, long dx, int n, int maxiter, unsigned char *out)
{
	unsigned long zx, zy, ax, ay, x2, y2, p;
	long mx, my;
	int left;

	while (n-- > 0) {
		zx = cx;
		zy = cy;
		for (left = maxiter; ; ) {
			mx = (long)zx < 0 ? -1 : 0;
			my = (long)zy < 0 ? -1 : 0;
			ax = (zx ^ mx) - mx;
			ay = (zy ^ my) - my;
			x2 = sq(ax, ax);
			y2 = sq(ay, ay);
			if ((x2 + y2) >> 26) {
				*out++ = left % 255 + 1;
				break;
			}
			p = sq(ax, ay);
			mx ^= my;
			p = (p ^ mx) - mx;
			zy = (p << 1) + cy;
			zx = x2 - y2 + cx;
			if (--left == 0) {
				*out++ = 0;
				break;
			}
		}
		cx += dx;
	}
}
