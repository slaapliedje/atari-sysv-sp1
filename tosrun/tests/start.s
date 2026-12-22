	.text
	.globl	_entry
_entry:
	move.l	4(%sp),-(%sp)
	jsr	_start
