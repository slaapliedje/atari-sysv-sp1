/*
 * tlink - the ATW800/2's transputer links from TOS (supervisor mode).
 *
 * Both link interfaces are laid out like an INMOS C011, with the byte
 * registers in the low byte of each word (Programmer's Manual,
 * "Programming the Transputer"; the offsets are the GfA demo's):
 *   +0x01 input data  +0x03 output data  +0x05 input status
 *   +0x07 output status  +0x11 reset (write) / error (read)  +0x17 analyse
 *
 * All calls must run in supervisor mode: the card sits above the ST's
 * 24-bit space on a TT, and the probes swap the bus-error vector.
 */
#ifndef TLINK_H
#define TLINK_H

typedef struct {
	volatile unsigned char *r;	/* the register block */
	const char *name;
} tlink;

typedef struct {
	unsigned long base;		/* the card's video memory, CPU address */
	unsigned long size;		/* its window: 2 MB */
	tlink fpga;			/* the T425 inside the FPGA */
	tlink c011;			/* TRAM slot 1 on "+T" cards; r = 0 if absent */
} atwcard;

/* 0 = found. Looks for the " cpm" id block at the top of each window the
 * address jumpers allow; a TT and a Mega STE have different addresses. */
int atw_find(atwcard *card);

long tl_ms(void);			/* milliseconds, from _hz_200 */
void tl_reset(tlink *l);		/* reset the transputer, drain the input */
int tl_put(tlink *l, int b, long ms);	/* 0 or -1 (timed out) */
int tl_get(tlink *l, long ms);		/* the byte, or -1 */
int tl_putword(tlink *l, unsigned long w);	/* little-endian */
int tl_canget(tlink *l);
int tl_canput(tlink *l);
int tl_getnow(tlink *l);		/* only after tl_canget */
void tl_putnow(tlink *l, int b);	/* only after tl_canput */

/* Reset, then POKE a word and PEEK it back: 1 = a transputer answers. */
int tl_alive(tlink *l);
/* Reset and boot code[] (code[0] = its length, as tasm.py emits). */
int tl_boot(tlink *l, const unsigned char *code);

/* bus-error-guarded access (probe.s): -1 = bus error */
long probe_rl(volatile void *a);
long probe_rw(volatile void *a);

#endif
