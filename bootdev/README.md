# bootdev: booting Atari System V from ACSI

Stock ASV boots only from SCSI. This directory holds what it takes to
boot from an ACSI disk (a TT's or Mega STE's DMA port, or an ST's with a
PAK68/3): so far the boot loader; the kernel's root on ACSI comes next.

    sh build.sh                    # ldacsi.bin and ldacsi.map (the mint GCC + the SVR4 binutils)
    python3 patch-loader.py IMAGE  # put it into an image's boot slice

The image then boots the same from SCSI, and from ACSI (TOS's DMAread
device 0-7) as far as the kernel: with the root still looked for on
SCSI, the kernel stops with `vfs_mountroot: no root filesystem`.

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
