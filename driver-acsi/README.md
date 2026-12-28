# acsi: disks on the ACSI port from Atari System V

The TT has the ST's ACSI port as well as SCSI, but ASV's own disk driver
knows SCSI only. This driver reaches a disk on the ACSI port: an old
ACSI hard disk, an SD-card adapter, or Hatari's `--acsi`.

```
acsistat                                  # what was found
mount -F ufs /dev/dsk/acsi0s6 /mnt        # a System V slice
mount -F pcfs /dev/dsk/acsi0sf /tos       # a TOS disk (pcfs)
```

## Devices

| Device | What |
|---|---|
| `/dev/dsk/acsiTsS` | block device: ACSI target T (0-7), slice S (0-f) |
| `/dev/rdsk/acsiTsS` | the same, raw |

Major 49, minor `T * 16 + S`. Slices work as in `../driver-ide`: `f` is
the whole disk, `0`-`e` come from the disk's System V label (a `UNX`
partition holding pdinfo and the VTOC), read when the driver loads and
at the first open of a disk.

## What it does and doesn't

- Reads and writes, block and raw, through the ST DMA chip. The chip
  reaches ST-RAM only, so every transfer goes through a 16 KB buffer
  there, which the module loader sets aside at boot.
- Blocks past the first 1 GB use 10-byte commands sent the ICD way.
  Disks and adapters that know it are reached up to 2 GB (the kernel's
  limit on a device's size); others up to 1 GB.
- A disk's size is what its Atari root sector or PC partition table
  says. A disk with neither is offered up to 2 GB and refuses what it
  does not have. (INQUIRY and READ CAPACITY are not used: the DMA chip
  moves 16 bytes at a time, and the end of a short answer stays in it.)
- **The floppy shares the DMA chip and its interrupt line.** While a
  command runs here the floppy's interrupt is switched off. Do not use
  the floppy and an ACSI disk at the same time.
- With no disk on the port, the try at boot takes about a second and
  says nothing.
- Booting from an ACSI disk is the patcher's `diskboot` feature
  (`bootdev/README.md`), tried in Hatari only.
- **Not yet:** mounting from `/etc/vfstab` at boot, making a label,
  anything that is not a disk.

## How it is built in

As `../driver-ide`: a loadable module filling the rows of an empty
`acsi` driver in the kernel (`master.d-acsi`), tried at every boot
through `/etc/conf/mod_try`. The patcher's `drivers` option installs
it.

## Tested

In Hatari (TT, `--acsi 0=` an ASV disk image, another target a TOS disk
image, a third a 1.3 GB disk):

- raw and block reads of whole slices match the image and stop at the
  end of the slice
- a UFS slice mounted read-write, files copied in, `fsck` clean, files
  identical after remounting
- raw and block writes read back identical
- a FAT16 TOS disk through pcfs
- reads and writes past 1 GB (the ICD commands)
- unload and reload; a TT with nothing on the port

On one real TT030 with an UltraSatan (a 1.8 GB TOS card at target 0):
found at boot, the card mounted through pcfs, the same data read twice
with identical checksums, no failed requests. Raw reads run at about
555 KB/s; the same TT's SCSI disk (a BlueSCSI) gives about 935 KB/s.
(Measure with `dd` without `skip=`: on a raw device dd reads through
what it skips.)

Writing was tried there too, on a second card in the UltraSatan's
other slot (target 1, found after reloading the module): single-sector
and 16- and 32-sector raw writes into unused sectors read back
identical, and the sectors either side stayed as they were.

**Not yet tried on real hardware:** an ACSI disk with a System V label
(a UFS filesystem on ACSI), and the floppy alongside.

A card put in while the system runs is found by loading the module
again: `modadmin -U acsi; modadmin -l acsi` (nothing on ACSI mounted).

## Files

| File | |
|---|---|
| `acsi.c`, `acsi.h` | the driver |
| `acsistat.c` | `acsistat [target]`: the disks, their slices and counters |
| `master.d-acsi` | the kernel's empty driver |
| `mkmod.sh` | builds the module |
