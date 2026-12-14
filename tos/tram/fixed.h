#ifndef FIXED_H
#define FIXED_H
#define FX_ONE	0x1000000L		/* 1.0 in 8.24 */
void fx_pixels(long cx, long cy, long dx, int n, int maxiter, unsigned char *out);
#endif
