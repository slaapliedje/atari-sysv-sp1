# pcfs: the TOS side of a disk, mounted from Atari System V

pcfs is a FAT12/16/32 filesystem for the ASV kernel. It lets Unix read
and write the GEMDOS partitions that TOS uses:

```
mkdir /tos
mount -F pcfs /dev/dsk/c1d0sf /tos            # first FAT partition, read-only
mount -F pcfs -o part=2 /dev/dsk/c1d0sf /tos2 # the second
mount -F pcfs -o rw /dev/dsk/c1d0sf /tos      # to change it as well
umount /tos
```

A mount is read-only unless `-o rw` is given (`-o rw,part=2` for both).
Unmount (or shut down properly) before going back to TOS.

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
- Names are case-sensitive, as on any Unix filesystem, and are shown
  as they are stored: what TOS wrote is in upper case (`/tos/AUTO`,
  not `/tos/auto`), long (VFAT) names keep their own case.
- Files are owned by root. On a read-only mount they are mode 444 and
  folders 555; on a writable one 644 and 755, or 444 and 555 where the
  FAT read-only attribute is set. Only root can change anything. FAT
  times are local time, as TOS writes them: `mount` passes the time
  zone it runs in (`TZ`) to the kernel.
- Several partitions of one disk can be mounted at once. One quirk:
  both lines in `/etc/mnttab` name the same device, so the stock `df`
  and `umount` can show or remove the wrong line. The kernel still
  unmounts the right one.
- `df` shows the size and free space; the free count is made on the
  first `df`, by reading the whole FAT.

Writing (`-o rw`):

- Files and folders can be made, written, appended to, cut short or
  made longer, renamed, moved between folders and removed, on FAT12,
  FAT16 (GEM and BGM partitions included) and FAT32.
- A name keeps the case it was made with. An 8.3 name in upper case
  is stored exactly as TOS would store it. An 8.3 name whose name part
  or extension is in lower case (`readme.txt`, `README.txt`) is stored
  the same way with the entry's case bits set: Unix, Linux and Windows
  show the lower case, TOS shows `README.TXT`. Any other name (longer,
  mixed case within a part, spaces, more than one dot) is stored as a
  long name with a short alias such as `LONGFI~1.TXT`: Unix, MiNT and
  Windows show the long name, plain TOS shows the alias.
- FAT cannot hold two names in one folder that differ in case only,
  because TOS and every other system would take them for the same
  file. Making `Readme.txt` beside `README.TXT` fails with "File
  exists". `mv README.TXT readme.txt` changes the case.
- The characters `" * / : < > ? \ |` and control characters cannot be
  used in a name, nor can a name end in a space or a dot.
- `chmod` sets or clears the FAT read-only attribute (from the owner's
  write bit). Owners, groups and the other mode bits are not stored;
  `chown` is accepted and does nothing. A changed file gets the archive
  attribute, as under TOS.
- A file that is removed while a program has it open stays readable
  until it is closed.
- Both copies of the FAT are kept the same. On FAT32 the free-space
  record is marked unknown at the first change and set right at
  unmount.
- Every change is handed to the disk when the call returns, so little
  is lost if the machine is switched off, but FAT has no journal: after
  a crash in the middle of a change, lost clusters or a half-made entry
  are possible.
- **Clean unmount.** FAT16 and FAT32 volumes carry a "cleanly
  unmounted" mark (a bit in FAT entry 1, which TOS ignores). pcfs
  clears it before the first change and sets it again at `umount`, at
  every `sync`, and at shutdown (`shutdown`, `init 0`, `init 6`
  unmount everything). So a volume is marked in use only while changes
  are on their way.
- A volume that is found marked in use (the machine lost power in the
  middle of a change, or another system left it so) is not mounted
  read-write: `mount` says so. Mount it read-only, check it on a PC or
  under TOS, or add `-o force` (`-o rw,force`) to write anyway; pcfs
  then leaves the mark as it found it. FAT12 volumes (floppies) and
  volumes whose FAT entry 1 holds something else have no mark and are
  always taken as clean.

Limits:

- **No checker yet.** pcfs does not verify a volume before writing to
  it. Do not mount a volume read-write that TOS or another system left
  damaged. An `fsck` for FAT is the next stage.
- **No links, devices or pipes**: FAT has none. `ln` and `mknod` fail.
- **Files end below 2 GB, volumes at 64 GB.**
- The root folder of a FAT12 or FAT16 volume has a fixed size and can
  fill up ("No space left on device") while the volume has room.
- **Running programs from it, and mmap.** Files can be read but not
  mapped, so `exec` of a file on it fails. Copy the program off first.

## Checking and repairing: fsck

    fsck -F pcfs /dev/dsk/c1d0sf          look only (the default, also -n)
    fsck -F pcfs -y /dev/dsk/c1d0sf       repair
    fsck -F pcfs -y /dev/dsk/usb0         a USB stick
    fsck -F pcfs -o part=2 /dev/dsk/c1d0sf

It finds the partition as `mount` does and checks that the FAT copies
agree, that every file's and folder's chain is whole and ends where its
size says, that no cluster is in two chains or in none, that "." and ".."
are right, and (FAT16/32) the cleanly-unmounted mark and FAT32's free
count. `-y` mends what it finds: a chain is ended where it goes wrong or
where its file ends, the later of two files sharing clusters loses them
(emptied, or shortened), lost clusters are freed, the copies are made
the same as the first and the mark is set clean. It will not repair a
mounted volume. Exit status: 0 clean, 1 repaired, 4 problems left (-n),
8 could not check.

A USB stick is read through the USB driver directly; a SCSI disk through
its raw device, where ASV cannot seek past 2 GB, so a FAT partition that
ends beyond 2 GB on a SCSI disk cannot be checked yet. `fsck.c` also
builds on the PC (`cc -o fsck fsck.c`) for disk image files.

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
filesystem types on ASV yet. It prints its version (`pcfs 0.4`) at boot.

## How it works

- **Kernel entry.** `master.d-pcfs` gives the kernel a filesystem row
  named `pcfs`. `pcinit()` fills in its operations at boot.
- **Reading and writing.** Everything goes through the kernel's buffer
  cache in 512-byte blocks. A change is left in the cache as a delayed
  write and the volume's blocks are sent to the driver at the end of
  each operation. The cache is emptied at mount and unmount, so after
  TOS has changed the disk, an unmount and a new mount see the change.
- **One operation at a time.** A sleep lock per mounted volume is held
  around every operation that reads or changes it.
- **Order of changes.** A new entry is written before the old one goes
  (rename), clusters are freed after the entry that names them, and a
  chain is linked before the size that needs it is written, so an
  interrupted change leaves lost clusters rather than two files
  sharing one.
- **Nodes.** Folders are known by their first cluster and files by the
  place of their directory entry, so the same file always gets the same
  node and inode number.

## Speed (pcfs 0.3, 2026-12-22)

Up to 0.2 every 512 bytes of a file was a disk request of its own. Now
file data moves in runs of up to 8 KB as far as it lies together on the
disk. The buffer cache still holds the volume in 512-byte blocks only: it
does not see that two buffers of different sizes overlap, and the FAT and
the folders are cached 512 bytes at a time. So a run goes through one 8 KB
buffer of the volume's own. (ngeteblk(8192) did this first and was up to
fifteen times slower: it throws out small buffers to make each large one.)
Reading stops a run at a block the cache holds, which may be newer than
the disk; the first 8 KB of a file go into the cache, the rest straight to
the reader. Writing brings cached copies up to date first.

900 KB in Hatari (no data cache, so the CPU's share is overstated):

| | 0.2 | 0.3 |
|---|---|---|
| SCSI read | 2.8 s | 1.4 s |
| SCSI write | 5.4 s | 4.6 s |
| USB read (ub 0.11) | 4.1 s | 3.5 s |
| USB write | 12.8 s, 2100 commands | 6.5 s, 569 commands |

On the real TT (SCSI: the TOS disk on a BlueSCSI; USB: a SanDisk Cruzer
Fit on the Lightning VME, the file copied from and to the hard disk):

| | 0.2 | 0.3 |
|---|---|---|
| SCSI read, 856 KB | 6.1 s | 1.7 s |
| USB read, 880 KB | 15.5 s | 12.2 s |
| USB write, 880 KB | 22.9 s | 12.8 s |

What is left of the write is the FATs and the folder entry, sent out at
the end of every write(2) by design.

## Free space (0.4)

df needs the number of free clusters. A FAT32 volume keeps it (FSInfo),
and pcfs takes it from there unless the volume was left in use. Without
one the FAT is counted, once per mount: in 8 KB runs straight from the
run's buffer, with a pause after each, so nothing else has to wait. A
15 GB volume over SCSI in Hatari at TT speed: 33 s, other logins answered
within 0.2 s. (0.3 went through the block cache entry by entry and froze
a real TT for five minutes with a USB stick.) The stock df computes in 32
bits and shows a volume over 4 GB too small; its "used" is right.

tests/fuzz.c makes random reads, writes, appends and truncations on a file
and compares them with memory (static build: rsync/asv-static-cc). It used
to compare with a UFS file, but ASV's UFS shows old data when a file is
made shorter and then longer again. Last run: 3600 operations on two FAT32
volumes and a FAT16 one, free space equal to fsck.fat's count, all clean.
