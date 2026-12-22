# bootdev: booting Atari System V from ACSI or IDE

Stock ASV boots only from SCSI. This directory holds what it takes to
boot from an ACSI disk (a TT's or Mega STE's DMA port, or an ST's with a
PAK68/3) or an IDE disk (a Thunder IDE or another adapter with the
Falcon's task file at 0xFFF00000) as well: the boot loader's part, the
kernel's, a boot script, and for IDE a TOS program that starts the
loader. The patcher's `diskboot` feature puts them into an image.

    sh build.sh                    # ldacsi.bin/.map (the mint GCC + the SVR4 binutils),
                                   # acsi.o and ide.o (the drivers, built in), rootof,
                                   # ASVBOOT.PRG
    python3 patch-loader.py IMAGE  # the loader part alone, into an image's boot slice

## IDE: ASVBOOT.PRG

A TT's ROM boots ACSI and SCSI disks and never touches IDE. ASVBOOT.PRG
(asvboot.c), in the AUTO folder of a boot floppy or TOS partition or run
from the desktop, does what U0boot does after TOS runs it: finds the
UNX partition on the IDE master (then the slave), the boot slice in its
VTOC, loads the loader the slice's header names and jumps to it with d4
= 16 or 17, the TOS device numbers for IDE. It counts down from 3 (any
key: TOS), probes the interface under a bus-error guard (no adapter:
back to TOS), and puts the loader's stack just below it in ST-RAM. The
loader then reads /stand and the kernel by polled PIO (LBA28: any CF
card, any drive since the mid-1990s).

## The kernel's part

The kernel picks its root in `devinit`, early: each driver's
`mapdevice` is asked in turn, and hd's, asked first, takes any boot. So
the loader marks an ACSI or IDE boot instead ('ACSI' or 'IDE ' at
bootargs+48, which nothing else uses, cleared on other boots; `ldargs`
wraps the loader's call that fills bootargs), and driver-acsi and
driver-ide, built into the kernel with `-DACSI_STATIC` / `-DIDE_STATIC`
(`acsistart`, from io_start: after the clock starts, before the root
is mounted), takes its ST-RAM buffer, probes the port and, seeing the
mark, sets `rootdev` to the same target or unit (+28) and slice (+40).

## The boot script

`/dev/root`, `/dev/rroot` and `/etc/vfstab` name the SCSI disk the
system was installed on. `rootdisk`, run first at boot (inittab
`rd::sysinit`, before bcheckrc), asks `rootof` for the root's device:
on ACSI (major 49) or IDE (48) it points them at the same slices there,
keeping the SCSI ones in /etc/opt/sp1/scsiroot; after a boot from SCSI
it puts them back.

Swap is the kernel's: `swapconf` adds it from the path `/dev/swap`
before init runs, so `/dev/swap` keeps naming the SCSI disk (a boot
from SCSI needs it), and at a boot from ACSI the built-in driver points
that path at the disk's swap-tagged slice, `/dev/dsk/acsiTsS` or
`/dev/dsk/ideUsS`.

## What the patch changes

- **U0boot** (the System V partition's first sector) masked every
  interrupt before its XBIOS DMAread calls. TOS's ACSI code waits on the
  200 Hz timer, so from ACSI the first read never returned; that is why
  the stock system boots only from SCSI. The `move.w #$2700,sr` becomes
  two nops (the sector's checksum word is fixed up).
- **The loader** (0x1C0000) runs its disks through the kernel's own hd
  driver and SCSI job layer over a polled NCR5380. Its job runner
  (0x1C3FF4) is replaced, for an ACSI boot only, by `ldrun`, which runs
  each job on the ACSI port: READ and WRITE (6 and 10 byte, ICD-style)
  go to the disk; TEST UNIT READY, INQUIRY, MODE SENSE (pages 3 and 4:
  16 heads by 63 sectors), READ CAPACITY and REQUEST SENSE are answered
  from the Atari root sector's size, since ACSI's DMA cannot read
  replies shorter than 16 bytes reliably.
- The entry's `subq.l #8,d4; move.l d4,bootcontroller` becomes
  `jsr ldentry; nop`: `ldentry` masks interrupts as U0boot used to,
  hands the TOS device to `ldboot`, and leaves d4 as before.
- The code sits after the loader's BSS (0x1D7AB0, up to 0x1D8600 in the
  196-sector boot slice); the loader's heap pointer (0x1C87FC), which
  began at its BSS end, now begins after it.

## Tested

In the emulator (the TT, TOS 3.06), with a patcher image (drivers,
diskboot) as the only disk: booted from ACSI 0, from SCSI 0, and from
the IDE master through ASVBOOT.PRG in the AUTO folder of a TOS drive,
in turn, each to the X login with root, swap, /stand, /var and /home on
the disk it came from. ASVBOOT.PRG on a TT with no IDE adapter goes
back to TOS. Not yet on real hardware.

## Traps found on the way

- Never repoint `/dev/swap` on disk: swapconf reads it before init, so
  the next boot from another bus panics with `swapadd failed`.
- sysmacros.h's user-side major()/minor() decode the old 16-bit dev_t;
  stat gives SVR4's 32-bit one (major above an 18-bit minor).

- The mint GCC (15.2.0) inlined a byte copy as
  `move.b (a0)+,(a0,d2.l)`; the 68k forms the destination after the
  increment, so every byte landed one place too far. `copy` is kept
  out of line.
- The loader's heap grows from its BSS end: anything placed there is
  overwritten by the first big read.

Copyright 2026 Slaapliedje. GNU General Public License version 2.
