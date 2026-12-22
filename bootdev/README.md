# bootdev: booting Atari System V from ACSI

Stock ASV boots only from SCSI. This directory holds what it takes to
boot from an ACSI disk (a TT's or Mega STE's DMA port, or an ST's with a
PAK68/3) as well: the boot loader's part, the kernel's, and a boot script.
The patcher's `acsiboot` feature puts them into an image.

    sh build.sh                    # ldacsi.bin/.map (the mint GCC + the SVR4 binutils),
                                   # acsi.o (driver-acsi, built in), rootof
    python3 patch-loader.py IMAGE  # the loader part alone, into an image's boot slice

## The kernel's part

The kernel picks its root in `devinit`, early: each driver's
`mapdevice` is asked in turn, and hd's, asked first, takes any boot. So
the loader marks an ACSI boot instead ('ACSI' at bootargs+48, which
nothing else uses; `ldargs` wraps the loader's call that fills
bootargs), and driver-acsi, built into the kernel with `-DACSI_STATIC`
(`acsistart`, from io_start: after the clock starts, before the root
is mounted), takes its ST-RAM buffer, probes the port and, seeing the
mark, sets `rootdev` to the same target (+28) and slice (+40) on ACSI.

## The boot script

`/dev/root`, `/dev/rroot` and `/etc/vfstab` name the SCSI disk the
system was installed on. `rootdisk`, run first at boot (inittab
`rd::sysinit`, before bcheckrc), asks `rootof` for the root's device:
on ACSI (major 49) it points them at the same slices on that target,
keeping the SCSI ones in /etc/opt/sp1/scsiroot; after a boot from SCSI
it puts them back.

Swap is the kernel's: `swapconf` adds it from the path `/dev/swap`
before init runs, so `/dev/swap` keeps naming the SCSI disk (a boot
from SCSI needs it), and at a boot from ACSI the built-in driver points
that path at the disk's swap-tagged slice, `/dev/dsk/acsiTsS`.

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

In the emulator (the TT, TOS 3.06), with the vanilla runtime image only on
ACSI 0: U0boot, the loader, /stand and the kernel all load from ACSI.
Not yet on a real ACSI disk.

## Traps found on the way

- The mint GCC (15.2.0) inlined a byte copy as
  `move.b (a0)+,(a0,d2.l)`; the 68k forms the destination after the
  increment, so every byte landed one place too far. `copy` is kept
  out of line.
- The loader's heap grows from its BSS end: anything placed there is
  overwritten by the first big read.

Copyright 2026 Slaapliedje. GNU General Public License version 2.
