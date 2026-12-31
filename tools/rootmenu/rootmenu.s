# rootmenu.s: a boot menu in the root sector of an Atari System V disk.
#
# The TT's ROM (TOS 3.06, dmaboot) reads sector 0 of each SCSI and ACSI
# device in turn and runs it when its words add up to 0x1234.  This code
# takes the place of the boot code in that sector (bytes 0 to 0x1BF; the
# partition table from 0x1C0 is left alone) and shows
#
#     Atari System V:  1 System V   2 TOS
#     (System V in 5 s)
#
#   1, or the countdown running out with System V the default: the
#      disk's System V partition (flag 0x41) is booted, whatever the
#      NVRAM boot preference says
#   2: back to the ROM, which goes on to the next disk (a TOS disk with
#      its own driver, say) or to the desktop.  When the NVRAM preference
#      is System V the ROM's copy of it is made TOS first, so the next
#      disk's loader (HDDriver's, say, which boots only what the preference
#      names) starts TOS; the NVRAM itself is not changed
#   Return: the default
#
# The default is System V unless the NVRAM preference names another
# system (TOS 0x80, MagiC 0x08, Linux 0x10, NetBSD 0x20): then TOS, so
# setboot and BOOTCONF still choose what happens without a key.  Alternate
# held at power-up skips the disk, as with Atari's loader.  The countdown
# is the byte at offset 7 (1-9 seconds; 0: no menu, the default at once).
# Byte 6 set to 1 makes System V the default whatever the preference says:
# PAK68/3 TOS has no NVRAM and always reports TOS (0x80).
#
# Entry, from the ROM: a0 this sector (in _dskbufp, 1 KB), d3 'DMAr', d4
# the DMAread device, d5 the NVRAM preference, d7 the device ACSI-style.
# The System V partition's boot sector (U0boot) is read 0x200 bytes past
# this sector and run with d3, d4, d5, d7 as given, d6 its sector, a3 the read
# routine (d6 sector, d5 count, a4 buffer, d4 device; d0 0 when it
# worked) and a5 where to go when it fails, as Atari's root loader does.
# Needs XBIOS DMAread (TOS 2.0 and later: TT, Falcon030, Mega STE).
#
# Build: build.sh (the SVR4 m68k GNU as: & immediates, # comments).
# Copyright 2026 Slaapliedje.  GNU General Public License version 2.

	.text
start:	bra.s	go			# 0
	bra.w	rd			# 2: the read routine, where Atari's loader has it
always:	.byte	0			# 6: 1 = System V is the default whatever
					#    the preference says (PAK68 TOS: always 0x80)
tsecs:	.byte	5			# 7: the countdown, seconds

go:	bclr	&2,0x4c5		# no C: from this disk (_drvbits)
	clr.w	0x446			# _bootdev: A:
	movem.l	%d3/%d5,-(%sp)
	cmp.l	&0x444d4172,%d3		# 'DMAr': a ROM that hands over DMAread devices
	bne	giveup
	move.l	&0x000bffff,-(%sp)	# Kbshift(-1)
	trap	&13
	addq.l	&4,%sp
	btst	&3,%d0			# Alternate held: leave the disk alone
	bne	giveup

	moveq	&'1',%d3		# the choice (d3: saved, and the traps keep it); System V...
	btst	&0,always(%pc)
	bne.s	1f
	move.b	%d5,%d0
	and.b	&0xf8,%d0
	beq.s	1f
	cmp.b	&0x40,%d0
	beq.s	1f
	moveq	&'2',%d3		# ...unless the NVRAM names another system
1:	moveq	&0,%d6
	move.b	tsecs(%pc),%d6
	beq	chosen
	lea	s_menu(%pc),%a6
	bsr.s	puts
sec:	lea	s_open(%pc),%a6		# "\r(System V in 5 s) "
	bsr.s	puts			# a6 is now at s_sysv
	cmp.b	&'1',%d3
	beq.s	2f
	lea	s_tos(%pc),%a6
2:	bsr.s	puts
	lea	s_in(%pc),%a6
	bsr.s	puts			# a6 is now at s_close
	moveq	&'0',%d0
	add.b	%d6,%d0
	bsr.s	putc
	bsr.s	puts
	move.l	0x4ba,%a5		# _hz_200: a second from now
	lea	200(%a5),%a5
wait:	move.l	&0x00010002,-(%sp)	# Bconstat(CON)
	trap	&13
	addq.l	&4,%sp
	tst.w	%d0
	beq.s	nokey
	move.l	&0x00020002,-(%sp)	# Bconin(CON)
	trap	&13
	addq.l	&4,%sp
	cmp.b	&13,%d0
	beq.s	chosen
	cmp.b	&'1',%d0
	beq.s	3f
	cmp.b	&'2',%d0
	bne.s	wait
3:	move.b	%d0,%d3
	bra.s	chosen

putc:	move.w	%d0,-(%sp)		# Bconout(CON, d0)
	move.l	&0x00030002,-(%sp)
	trap	&13
	addq.l	&6,%sp
	rts
puts:	moveq	&0,%d0			# a6: the string, left after its NUL
	move.b	(%a6)+,%d0
	beq.s	7f
	bsr.s	putc
	bra.s	puts
7:	rts

nokey:	cmp.l	0x4ba,%a5
	bhi.s	wait
	subq.b	&1,%d6
	bne.s	sec
chosen:	lea	s_nl(%pc),%a6
	bsr.s	puts
	cmp.b	&'2',%d3
	beq.s	tos

	lea	start(%pc),%a4		# the System V partition: flag 0x41
	lea	0x1c6(%a4),%a0
	moveq	&3,%d1
4:	move.b	(%a0),%d0
	and.b	&0xf9,%d0
	cmp.b	&0x41,%d0
	beq.s	found
	lea	12(%a0),%a0
	dbf	%d1,4b
	bra.s	giveup
found:	move.l	4(%a0),%d6		# its first sector: U0boot
	moveq	&1,%d5
	lea	0x200(%a4),%a4
	bsr.s	rd
	tst.l	%d0
	bne.s	giveup
	move.l	%a4,%a0
	move.w	&255,%d1
	moveq	&0,%d0
5:	add.w	(%a0)+,%d0
	dbf	%d1,5b
	cmp.w	&0x1234,%d0
	bne.s	giveup
	lea	rd(%pc),%a3
	lea	fail(%pc),%a5
	movem.l	(%sp)+,%d3/%d5
	jmp	(%a4)

# TOS: the ROM (TOS 2.05 to 3.06) loads d5 from its copy of the preference
# for each disk, "move.w pref.w,d5" 14 bytes before where we return to.
# A System V preference there becomes TOS (0x40 -> 0x80) for the next disk.
tos:	move.l	8(%sp),%a0
	cmp.w	&0x3a38,-14(%a0)
	bne.s	giveup
	move.w	-12(%a0),%a0
	cmp.w	&0x40,(%a0)
	bne.s	giveup
	asl.w	(%a0)
giveup:	addq.l	&8,%sp
fail:	move.l	0x4f2,%a0		# _sysbase: a ROM older than 22 April 1987
	move.l	24(%a0),%d0		# wants d7 0xE0 back, as Atari's loader does
	swap	%d0
	cmp.l	&0x19870422,%d0
	bcc.s	6f
	move.w	&0xe0,%d7
6:	rts

rd:	move.w	%d4,-(%sp)		# DMAread(d6, d5, a4, d4)
	move.l	%a4,-(%sp)
	move.w	%d5,-(%sp)
	move.l	%d6,-(%sp)
	move.w	&42,-(%sp)
	trap	&14
	lea	14(%sp),%sp
	rts

s_menu:	.byte	13,10
	.ascii	"Atari System V:  1 System V   2 TOS"
s_nl:	.byte	13,10,0
s_open:	.byte	13			# s_sysv follows s_open, and s_close
	.asciz	"("			# follows s_in: puts relies on it
s_sysv:	.asciz	"System V"
s_tos:	.asciz	"TOS"
s_in:	.asciz	" in "
s_close: .asciz	" s) "
	.even
end:
