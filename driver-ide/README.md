# ide: IDE disks from Atari System V

A driver for IDE (ATA) disks on the Falcon-style interface at
`0xF00000`, which is where an IDE adapter for the TT puts it (Thunder
IDE and similar) and what Hatari emulates with `--ide-master`. ASV's own
disk driver knows SCSI only.

```
idestat                                   # what was found
mount -F ufs /dev/dsk/ide0s6 /mnt         # a System V slice
mount -F pcfs /dev/dsk/ide0sf /tos        # a TOS disk (pcfs)
```

## Devices

| Device | What |
|---|---|
| `/dev/dsk/ideUsS` | block device: unit U (0 master, 1 slave), slice S (0-f) |
| `/dev/rdsk/ideUsS` | the same, raw |

Major 48, minor `U * 16 + S`.

- Slice `f` is the whole disk, whatever is on it. Use it for a TOS disk
  with pcfs.
- Slices `0`-`e` exist only on a disk with a System V label, laid out as
  ASV's own disks are: an Atari root sector with a `UNX` partition, the
  pdinfo sector one sector into it and the VTOC after that. A disk image
  made for SCSI ID 0 has exactly that, so it can be written to an IDE
  disk and its slices mounted.
- The label is read when the driver loads and again at the first open of
  a unit.

## What it does and doesn't

- Polled PIO, 28-bit LBA (CHS for a drive without LBA). No interrupt is
  used.
- Reads and writes, block and raw. A drive that knows FLUSH CACHE is
  flushed when its last slice is closed.
- Bytes are in Atari order, as TOS and the Falcon have them. A disk
  written on a PC adapter is byte-swapped, there as here.
- The first 2 GB of a slice or disk are reachable (a kernel limit on
  device sizes, as for USB sticks).
- Booting from IDE: the patcher's `diskboot` builds this driver into the
  kernel and starts the system with `ASVBOOT.PRG` (see `../bootdev`).
- **Not yet:** as a module, mounting from `/etc/vfstab` at boot (the
  module loads after the boot's mounts: mount by hand or from an rc
  script; built in with `diskboot` it is there in time), making a label (no
  `V_*` ioctls: label the disk on SCSI or write an image), ATAPI, disks
  over 128 GB beyond their first 128 GB.

## How it is built in

A loadable module (`../dlm`). The kernel keeps an empty `ide` driver,
block and character (`master.d-ide` with the loader's `spare.o`), and
the module fills its rows when it loads. `/etc/init.d/dlm` tries it at
every boot (`/etc/conf/mod_try`); it loads only where the task file
answers and a drive identifies itself, and says nothing otherwise.

The patcher's `drivers` option installs all of it. By hand:
`sh mkmod.sh ../dlm/asv/build/exports OUTDIR` on the PC makes the
module.

## Tested

In Hatari (TT, `--ide-master` an ASV disk image, `--ide-slave` a TOS
disk image):

- raw and block reads of whole slices match the image, and stop at the
  end of the slice
- a UFS slice mounted read-write, files copied in, unmounted, `fsck`
  clean, files identical after remounting
- raw and block writes read back identical
- a FAT16 TOS disk mounted with pcfs, a file identical to the original
- unload and reload; a machine without an IDE interface (the module
  refuses to load)

**Not yet run on real hardware.**

## Files

| File | |
|---|---|
| `ide.c`, `ide.h` | the driver |
| `idestat.c` | `idestat [unit]`: the drives, their slices and counters |
| `master.d-ide` | the kernel's empty driver |
| `mkmod.sh` | builds the module |
