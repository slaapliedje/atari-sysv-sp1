| probe.s - read an address with the bus-error vector guarded.
| Supervisor mode. Returns the value, or -1 if the access bus-errors
| (so a long that really reads 0xFFFFFFFF looks like a bus error: the
| callers only probe for known non -1 patterns).
|
|   long probe_rl(volatile void *a);	a long
|   long probe_rw(volatile void *a);	a word, zero-extended

	.text
	.globl	_probe_rl
	.globl	_probe_rw

_probe_rl:
	moveq	#1,%d0
	bra.s	probe
_probe_rw:
	moveq	#0,%d0
probe:
	movea.l	4(%sp),%a0
	move.l	0x8.w,%a1		| the old bus-error vector
	move.w	%sr,-(%sp)
	move.l	%sp,%d1			| where to come back to
	ori.w	#0x0700,%sr
	move.l	#berr,0x8.w
	tst.w	%d0
	beq.s	1f
	move.l	(%a0),%d0
	bra.s	2f
1:	moveq	#0,%d0
	move.w	(%a0),%d0
2:	nop				| let the access finish
	bra.s	done
berr:	move.l	%d1,%sp			| drop the exception frame
	moveq	#-1,%d0
done:	move.l	%a1,0x8.w
	move.w	(%sp)+,%sr
	rts
