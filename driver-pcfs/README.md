# pcfs: the TOS side of a disk, mounted from Atari System V

pcfs is a read-only FAT12/16/32 filesystem for the ASV kernel. It lets
Unix read the GEMDOS partitions that TOS uses:

```
mkdir /tos
mount -F pcfs /dev/dsk/c1d0sf /tos            # first FAT partition
mount -F pcfs -o part=2 /dev/dsk/c1d0sf /tos2 # the second
umount /tos
```

Give it the whole-disk device (slice `f`). It finds the partition from:

- the Atari (AHDI) root sector: GEM, BGM and F32 partitions, including
  those in an XGM chain
- otherwise a PC (MBR) partition table: types 01, 04, 06, 0B, 0C and 0E
- a device that starts with a FAT boot sector (a floppy image, say),
  which is mounted as it is

`part=N` counts FAT partitions from 1, in the order they appear.

What works:

- GEMDOS partitions are read as FAT16 whatever their cluster count, as
  TOS does, with logical sectors of any size from 512 bytes up. BGM
  partitions use 1 KB or larger sectors.
- Long (VFAT) names are shown. Plain 8.3 names are shown in lower case.
  Lookups ignore case, so `/tos/auto` and `/tos/AUTO` are the same
  folder.
- Files are owned by root, mode 444; folders are mode 555. FAT times
  are local time, as TOS writes them: `mount` passes the time zone it
  runs in (`TZ`) to the kernel.
- Several partitions of one disk can be mounted at once. One quirk:
  both lines in `/etc/mnttab` name the same device, so the stock `df`
  and `umount` can show or remove the wrong line. The kernel still
  unmounts the right one.
- `df` shows the size and free space; the free count is made on the
  first `df`, by reading the whole FAT.

What doesn't, yet:

- **Writing.** Every change returns "Read-only file system". Writing,
  and an `fsck` for FAT, are the next stage.
- **Running programs from it, and mmap.** Files can be read but not
  mapped, so `exec` of a file on it fails. Copy the program off first.

## Build and install

On the PC:

```sh
sh build.sh      # pcfs.o (kernel part) and mount (static program)
```

The patcher's `pcfs` option does the install below while it builds an
image, and makes `/tos`.

Copy `install.sh`, `pcfs.o`, `mount` and `master.d-pcfs` to the TT and
run, as root:

```
sh install.sh
init 6
```

`install.sh` puts the mount command in `/usr/lib/fs/pcfs` and
`/etc/fs/pcfs`, adds `/etc/master.d/pcfs` and `/boot/PCFS`, adds
`INCLUDE:PCFS` to `/stand/system` and relinks the kernel with
`buildsys`, as `amx` does. pcfs is linked into the kernel like s5 and
bfs, not loaded as a module, because the DLM loader doesn't do
filesystem types on ASV yet. It adds 7.5 KB to the kernel and prints
`pcfs 0.1 (read-only)` at boot.

## How it works

- **Kernel entry.** `master.d-pcfs` gives the kernel a filesystem row
  named `pcfs`. `pcinit()` fills in its operations at boot.
- **Reading.** Everything goes through the kernel's buffer cache in
  512-byte blocks. The cache is emptied at mount and unmount, so after
  TOS has changed the disk, an unmount and a new mount see the change.
- **Nodes.** Folders are known by their first cluster and files by the
  place of their directory entry, so the same file always gets the same
  node and inode number.
