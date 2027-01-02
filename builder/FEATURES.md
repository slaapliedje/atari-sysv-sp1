# The patcher's features

One section per directory under `builder/features/`, in the order
`python3 builder/asvbuild.py --list` prints them. The facts come from each
feature's `feature.json`, `host.py` (runs on the PC) and `install.sh` (runs
on the Atari as root).

How to read the sections:

- **Needs** is `requires` in `feature.json`. The patcher adds what a feature
  needs by itself.
- **Live update** says whether `builder/asvlive.py` can add the feature to a
  running system over the network. "No" means `"live": false`: the feature
  changes the disk's slices, the boot sectors or the kernel files and comes
  only with a new image. A feature that needs one of those can be added to a
  running system only if that one is already installed there.
- **Settings** are files an owner may change after the install. For the
  files a feature lists under `settings`, a live update keeps the owner's
  version and puts the patcher's beside it; `asvsettings` on the Atari shows
  both and switches between them.
- **Config** files are scripts and tables the patcher revises from version
  to version that an owner may have edited too (the X session's scripts
  under `config` in the x11 feature, `/etc/opt/sp1/profile`). They are
  handled as rpm handles a package's configuration. The patcher keeps a copy
  of each as it last wrote it, in `/etc/opt/sp1/pristine`. On an update, a
  file that still matches that copy is replaced. A file that was edited
  since stays, and the patcher's new one is written beside it as `FILE.new`.
  On the first update from patcher 1.8.2 or older there is no copy to
  compare with: the new file goes in and the one that was there is saved as
  `FILE.old`. `asvsettings` lists both kinds.
- Options marked *(advanced)* name build inputs on the PC (a folder, a
  prebuilt program). A release bundle fills them in.
- Every command sp1 installs has a manual page: `man sp1` lists them.

| Feature | Purpose | Needs | Live update |
|---|---|---|---|
| amx | Runs Amiga UNIX (AMIX 2.1) programs | drivers | yes |
| apkg | The AMIX package client | amx, net, optfs | yes |
| bash | GNU bash 5.2 | - | yes |
| bootmenu | Menu at power-up: System V or TOS | - | no |
| cde | The CDE desktop as an X session | motif | yes (X restarts) |
| check | asvcheck: finds what is wrong | - | yes |
| clock | Time from the network, time zone | net | yes |
| datadisk | A second disk, formatted and mounted | - | no |
| diskboot | Boot from an ACSI or IDE disk | drivers | no |
| drivers | The module loader and every sp1 driver | - | yes |
| games | NetHack, the city games, the BSD games | amx, optfs | yes |
| ident | Record of what the image was built with | - | yes |
| ircii | ircII with TLS, and xirc | net, amx, optfs, manx | yes |
| kernel-ttram | Kernel uses all the TT-RAM | - | no |
| login | X or text login, serial terminal | - | yes |
| manx | Manx web browser and mail | amx, optfs | yes |
| motif | Motif 2.3.8 and its mwm | apkg, x11 | yes (X restarts) |
| net | Network set-up | drivers | yes |
| optfs | Bigger system disk, /opt on its own filesystem | - | no |
| pcfs | TOS (FAT) partitions, read and write | - | yes |
| rsync | rsync | net | yes |
| ssh | SSH server (Dropbear) | net, amx | yes |
| startup | A quicker boot, and `shutdown` that is safe to switch off after | - | yes |
| tmod | MOD player | drivers | yes |
| tosrun | TOS and GEM programs on Unix | - | yes |
| tuning | A faster system | - | no |
| users | Passwords and a user account | - | yes |
| x11 | X11R6.3 on the ATW800/2 or a Nova/Mach64 | drivers, optfs | yes (X restarts) |

"X restarts" (`live_stop_x`): X keeps running while the files change. In
run level 4 the new programs start at the next boot: with `--reboot` (the
window's reboot box) the update ends with one.

Whatever features are chosen, the installer also makes `/opt/sp1/bin`,
`/opt/sp1/lib`, `/etc/opt/sp1`, `/etc/opt/sp1/boot` and `/var/opt/sp1`,
writes `/etc/opt/sp1/profile` (it puts `/opt/sp1/bin` on the PATH and
`/opt/sp1/man` on the MANPATH, and is read from `/etc/profile`), installs
`asvsettings` and the manual pages, and records the installed features in
`/etc/opt/sp1/features`. On a system with no `man` command it installs a
small one in `/opt/sp1/bin`.

---

## amx - AMIX programs (version 3)

Runs Amiga UNIX (AMIX 2.1) programs on Atari System V. A kernel module
translates the system calls, and AMIX's shared C library is put where AMIX
programs look for it. apkg, Manx, the games, ircII and Dropbear need it.

**Installs**

- The module `/etc/conf/mod.d/amx`, added to `/etc/conf/mod_load` so that it
  is loaded at every boot, and loaded at once.
- AMIX's libraries in `/opt/sp1/amx`; `/usr/amx` is a link to it. A
  `netcf` file there is a copy of `/etc/netconfig` for AMIX's network
  library. The install stops if `straddr.so`, `tcpip.so` or `resolv.so` is
  missing.
- `/var/opt/sp1/amx` with empty `utmp`, `utmpx`, `wtmp`, `wtmpx` (the login
  records of AMIX programs); `/var/amx` is a link to it.

AMIX's libraries are Commodore's and are not part of the patcher. With
`amx_tar` empty the PC downloads AMIX 2.1's core package from
pkg.amigaux.org and keeps it in `~/.cache/asv-patcher`.

**Options**

| Option | Default | Meaning |
|---|---|---|
| `amx_tar` | empty | *(advanced)* An `amx.tar` or a `core-2.1.pkg` to use instead of the download. |
| `module` | empty | *(advanced)* A prebuilt module. Empty: built on the PC against the drivers feature's symbol list. |

**Needs** drivers. **Live update** yes. **Settings** none.

**Tried on** The repo states nothing about hardware for this feature.

## apkg - the AMIX package client (version 3)

Installs apkg and its package engine from pkg.amigaux.org, through sp1's
hooks. The hooks refuse a package that would put files outside `/opt/amix`,
except for the paths listed in `/etc/apkg.allow`, and point the package's
programs at `/usr/amx`. The install ends with `apkg update`, which needs the
network.

**Installs**

- The two packages (apkg and its engine) with `amix/apkg-setup.sh`, the
  hooks `apkg-pkgadd` and `apkg-pkgrm`, and `amixify`, all three in
  `/usr/amx/bin` (which is `/opt/sp1/amx/bin`).
- `/opt/amix` for the packages, `/opt/apkg/cache` (set as `cachedir` in
  `/etc/apkg.conf`) and `/opt/apkg/tmp` for unpacking.
- `/etc/apkg.allow`.
- `space=nocheck` in `/var/apkg/admin`, because the engine counts a
  package's room against `/` although `/opt` is another filesystem.
- With `amix_base_stub=yes`, a package record `/var/sadm/pkg/amxbase` so
  that CDE's dependency on amix-base is met.

An older patcher's `/home/opt/amix` is moved to `/opt/amix`.

**Options**

| Option | Default | Meaning |
|---|---|---|
| `amix_base_stub` | `yes` | `yes` or `no`. Register amix-base as installed without installing AMIX's init scripts. |
| `pkgdir` | a folder on the PC | *(advanced)* Folder with the two package files. |
| `apkg` | `APKG-0.3.18.pkg` | *(advanced)* The apkg package file. |
| `apkgeng` | `APKGENG-1.12.10.pkg` | *(advanced)* The engine package file. |
| `amixify` | empty | *(advanced)* A prebuilt amixify. Empty: built on the PC. |

**Needs** amx, net, optfs. **Live update** yes.

**Settings** `/etc/apkg.allow` (edit by hand; see `apkgallow(4)`).
Afterwards: `apkg install NAME`.

**Tried on** Nothing stated in the repo for this feature.

## bash - bash 5.2 (version 2)

Installs GNU bash 5.2.37 as a static program, with its manual (`man bash`).
The base images' own bash is 2.05b from 2002, in `/usr/local/bin`; it is
left alone. Logins whose shell is that old bash get the new one
(`login_shell=keep` leaves them); logins with any other shell, and root's
empty one, are not changed. In X, a terminal window of a login without a
shell of its own (root) starts the new bash when it is installed. To make
it another user's shell, put `/opt/bash/bin/bash` in the last field of the
user's line in `/etc/passwd`. With the optfs feature `/opt` is its own filesystem; the
users feature sees to it that System Maintenance Mode still gets a shell
for a root whose shell is there. bash is third-party and has its own
documentation.

One thing this build lacks: `[[ string =~ regex ]]`, because the system has
no POSIX regular expression library.

**Installs** `/opt/bash/bin/bash`, linked from `/opt/sp1/bin/bash`;
`/opt/sp1/man/cat1/bash.1`; a line in `/etc/shells` where that file exists.

**Options**

| Option | Default | Meaning |
|---|---|---|
| `bash` | a path on the PC | *(advanced)* The built bash program. |

**Needs** nothing. **Live update** yes. **Settings** none.

## bootmenu - Boot menu at power-up (version 2)

Puts a menu in the disk's root sector, shown when the TT starts from this
disk: 1 System V, 2 TOS, with a countdown. Return, or the countdown running
out, takes the default. With `default=nvram` the default is System V unless
the TT's NVRAM boot preference names another system (TOS, MagiC, Linux,
NetBSD): then it is TOS. Choosing TOS hands back to the TT, which goes on
to the next disk or the desktop. When the preference is System V, that
next disk is told TOS (the NVRAM is not changed), so a TOS disk with
HDDriver, whose loader boots only what the preference names, starts.
Holding Alternate at power-up skips the disk.

**Installs** Nothing in the filesystem. The PC writes `rootmenu.bin` (built
from `tools/rootmenu`) over bytes 0 to 0x1BF of the image's sector 0, keeps
the partition table and fixes the sector's checksum. It refuses an image
with no System V (UNX) partition in the root sector's table. This is done
after the in-system steps.

**Options**

| Option | Default | Meaning |
|---|---|---|
| `seconds` | `5` | Countdown in seconds. The window offers 5, 3, 9 and 0; 0 means no menu. The code accepts 0 to 9. |
| `default` | `nvram` | `nvram`: follow the boot preference. `system-v`: System V is always the default (for an ST with a PAK68/3, whose TOS has no NVRAM and always reports TOS). |

**Needs** nothing. **Live update** no (new image only). **Settings** none;
the boot preference itself is set with BOOTCONF.APP, SETBOOT.PRG or ASV's
setboot.

**Tried on** The description says it needs TOS 2.0 or later (TT, Falcon030,
Mega STE), and that EmuTOS never runs a disk's root sector, so there it
changes nothing. No statement about tests on real hardware.

## cde - CDE on X11 (version 9)

Installs the CDE 2.5 packages from pkg.amigaux.org with `apkg install cde`
and adds the CDE desktop as a choice on the xdm login screen. xdm stays the
login screen; CDE's dtlogin is not used. About 75 MB are downloaded during
the build.

**Installs**

- The CDE packages, in `/opt/amix` (with links such as `/usr/dt` that
  `/etc/apkg.allow` permits).
- `/opt/sp1/lib/dtwm`, the session's start script: it sets the display to
  127.0.0.1, adds CDE's font aliases to the X server's font path, starts
  `dtsession`, and starts `dtwm` alone if `dtsession` fails.
- A line `dtwm /opt/sp1/lib/dtwm CDE` in `/etc/X11/wms`.
- An empty `fonts.dir` beside CDE's `fonts.alias` if there is none.
- `/opt/sp1/lib/dtfontalias`, which writes the short alias list the session
  uses (`/var/opt/sp1/cde/fontaliases`): the aliases this system has fonts
  for, with the Latin-1 system font (menus, titles, labels) on Lucida Sans
  where the package's list has the serif Lucida Bright.
- `/etc/dt/config/C/sys.dtwmrc`, CDE's workspace menu with "Restart or
  shut down..." (the `ttlogout` dialog) above its own "Log out...".
- It removes the package's `cde-rpc` boot scripts when AMIX's
  `/usr/lib/amix/rc.subr` is not there.

**Options** none.

**Needs** motif (and through it apkg, x11, amx, net, optfs, drivers).
**Live update** yes; the new X programs start at the next boot.

**Settings** none of its own. `setwm dtwm` or the chooser on the login
screen picks the session.

**Tried on** Nothing stated in the repo for this feature.

## check - asvcheck (version 2)

Installs `asvcheck`, a program to run as root when something does not work
after patching. It looks at the network, the clock, the screen and the
disks, says what is wrong and what to do, and changes nothing. The details
go to `/tmp/asvcheck.txt`. It works without a network. Another user can run
it too; it then says that some checks are left out.

**Installs** `/opt/sp1/bin/asvcheck`.

**Options** none. **Needs** nothing. **Live update** yes. **Settings**
none.

**Tried on** Nothing stated.

## clock - time from the network, time zone (version 3)

Sets the clock from the clock chip at boot, then from an NTP time server at
boot and every hour, and sets the time zone. ASV's own zone files are from
1991, so the PC works out the zone's daylight-time rule for every year up
to 2037 and the system writes the current year's rule into `/etc/TIMEZONE`.

**Installs**

- `/opt/sp1/bin/ttntp` (SNTP client, also reads the clock chip).
- `/opt/sp1/bin/tzyear`: writes this year's rule from
  `/etc/opt/sp1/tzyears` into `/etc/TIMEZONE`.
- `/etc/init.d/ttntp`, linked as `/etc/rc2.d/S99ttntp`. It acts only at
  boot. It runs `tzyear`, sets the clock from the chip, then asks the
  server; if there is no answer it tries again every 15 seconds, 39 more
  times, in the background.
- A line in root's crontab, at 23 minutes past every hour: `tzyear`, then
  `ttntp` if a server is set.
- `/etc/opt/sp1/clock` (SERVER, CHIP) and, unless `zone=keep`,
  `/etc/opt/sp1/tzyears`. For a zone whose changes do not fit in a TZ
  rule, a zone file is compiled with `zic` instead and TZ is set to
  `:NAME`; the build log says that listing files with dates will then be
  slow.

**Options**

| Option | Default | Meaning |
|---|---|---|
| `server` | `pool.ntp.org` | The time server. Empty: no network time. |
| `chip` | `tos` | `tos`: the clock chip keeps local time, as TOS does. `gmt`: the chip keeps GMT, as stock System V expects. |
| `zone` | `auto` | `auto`: the zone of the computer running the patcher. `keep`: leave the image's zone. `US/Eastern`, `US/Central`, `US/Mountain`, `US/Pacific`, `GMT`, or another zone name the PC knows. |
| `ttntp` | a path on the PC | *(advanced)* The built ttntp program. |

**Needs** net. **Live update** yes.

**Settings** `/etc/opt/sp1/clock`, `/etc/TIMEZONE`, `/etc/opt/sp1/tzyears`.
Edit `/etc/opt/sp1/clock` by hand (`clock(4)`); `/etc/TIMEZONE` is rewritten
by `tzyear` whenever `tzyears` has a line for the year.

**Tried on** The description says ttntp was measured on a real TT (a clock
an hour and a half slow set to within a hundredth of a second).

## datadisk - a second disk, formatted and mounted (version 4)

Makes a second disk image beside the system's, labelled and formatted, and
sets the system up to mount it at every boot. ASV cannot use a filesystem
bigger than 2 GB, so the disk is cut into filesystems of at most 2047 MB:
the first is mounted at `/data`, the next at `/data2`, `/data3` and so on.
A boot without the disk goes on without `/data`.

**Installs**

- The image: `NAME-data.img` beside the system image, or `HD<id>.bin` on an
  SD card.
- Device nodes `/dev/dsk/c<id>d0s0-f` and `/dev/rdsk/c<id>d0s0-f` where
  missing.
- A ufs filesystem on each slice, lines for `/data...` in `/etc/vfstab`
  (not mounted automatically by `mountall`), and
  `/etc/opt/sp1/datadisk.conf`.
- `/etc/init.d/datadisk`, linked as `/etc/rc2.d/S03datadisk` and
  `/etc/rc0.d/K85datadisk`. It mounts the filesystems if the disk answers,
  never checks one that is mounted, and runs a full `fsck` only when the
  quick check says it is needed.

**Options**

| Option | Default | Meaning |
|---|---|---|
| `size` | `2` | Size of the whole disk in GB: 1, 2, 4, 8 or 16. |
| `id` | `1` | The disk's SCSI ID on the machine: 1, 2, 3, 5 or 6. |

**Needs** nothing. **Live update** no (new image only).

**Settings** `/etc/opt/sp1/datadisk.conf` (`datadiskconf(4)`), by hand.

**Tried on** The source says a 2047 MB slice formats, mounts and checks in
Hatari, also when it starts past the 6 GB mark, and that a 4 GB slice does
not. The description notes that on an SD card a data disk of 4 GB or more
needs exFAT.

## diskboot - boot from an ACSI or IDE disk (version 2)

Lets the finished image boot from an ACSI disk (target 0-7) or an IDE disk
(an adapter at 0xF00000, master or slave) as well as from SCSI. The boot
loader gets ACSI and IDE code, the kernel gets the acsi and ide drivers
built in, and a boot script points the root at the disk the system came
from.

**Installs**

- On the PC: the loader in the image's boot slice is patched
  (`bootdev/patch-loader.py`), and `ASVBOOT.PRG` with an `ABOUT.TXT` is
  written to a folder `IDE boot only` beside the image.
- `/boot/ACSI` and `/boot/IDE` (the full drivers) with `INCLUDE:ACSI` and
  `INCLUDE:IDE` in `/stand/system`; `acsi` and `ide` are taken out of
  `/etc/conf/mod_try`. The kernel is relinked.
- `/sbin/rootof` and `/sbin/rootdisk`, and a line
  `rd::sysinit:/sbin/rootdisk` in `/etc/inittab` before the `fs` line.
- `/etc/opt/sp1/boot/ASVBOOT.PRG`, a copy of the TOS program.

The TT's ROM boots ACSI disks by itself. It never boots IDE: for IDE, put
`ASVBOOT.PRG` in the AUTO folder of a boot floppy or TOS partition, or run
it from the desktop.

**Options**

| Option | Default | Meaning |
|---|---|---|
| `build` | a folder on the PC | *(advanced)* The built `bootdev` folder. |

**Needs** drivers. **Live update** no (new image only). **Settings** none.

**Tried on** "Tested in Hatari only" (description). IDE needs a drive with
LBA. Do not use the floppy while an ACSI disk is busy.

## drivers - the module loader and every sp1 driver (version 5)

Links the module loader (DLM) into the kernel and installs every sp1 driver
as a module that loads only where its hardware answers. A card that is not
there costs nothing.

**Installs**

- The loader: `/boot/DLM`, spare driver rows, `/sbin/modadmin`,
  `/sbin/mkksym`; `/etc/init.d/dlm` linked as `/etc/rc2.d/S02dlm`;
  `/etc/conf/mod_register`, `mod_load`, `mod_try`.
- Modules in `/etc/conf/mod.d`: `dp` (DaynaPORT SCSI/Link), `nu` (NetUSBee
  Ethernet), `md` (WiFi through a SidecarTridge running MD/Net), `tlk`
  (the ATW800/2's transputer links), `ub` (USB on the Lightning VME or
  the NetUSBee), `snd` (sound, loaded at boot), `midi`, `ide`, `acsi`,
  `ktt` (kernel code in TT-RAM).
- Device nodes: `/dev/dp0`, `/dev/en0` (the Riebl's, stock driver),
  `/dev/nu0`, `/dev/md0`, `/dev/link0` and `/dev/link1` (root and the new
  group `tlk` only), `/dev/audio`, `/dev/midi`, `/dev/midit`,
  `/dev/dsk/ide0s0-f` and `ide1s0-f`, `/dev/dsk/acsi0s0-f` to `acsi7s0-f`
  (with raw nodes), `/dev/ub0`, `/dev/dsk/usb0-3`, `/dev/joy0-3`.
- Commands in `/opt/sp1/bin`: `ubtool`, `mdstat`, `idestat`, `acsistat`.
- USB: `/etc/init.d/ub` (linked as `/etc/rc2.d/S75ub` and
  `/etc/rc0.d/K75ub`), which loads the module and starts `ubtool daemon`
  where a host controller answers; `/etc/opt/sp1/ub`.
- `/etc/init.d/ktt` (linked as `/etc/rc2.d/S99ktt`) and `/etc/opt/sp1/ktt`.
- `/etc/opt/sp1/boot/vmeok` and `/etc/init.d/vmecard` (linked as
  `/etc/rc2.d/S05vmecard`): with a graphics card in the VME slot the stock
  Riebl driver's probe stays moved out of the way, because the card's
  memory answers at the Riebl's address and the stock driver then hangs
  the boot. With no such card the probe goes back and a Riebl is found
  from the next boot on. The result is in `/etc/opt/sp1/vmecard`.
- `/etc/opt/sp1/netusbee/nuup.sh` and `strcf.nu`, to bring the NetUSBee's
  Ethernet up by hand.
- Empty `ide` and `acsi` rows in the kernel for the modules to fill, unless
  diskboot has built the full drivers in. The kernel is relinked and the
  build reboots.

**Options**

| Option | Default | Meaning |
|---|---|---|
| `usb_bus` | empty | The USB card when a TT has both: `lightning` or `netusbee`. Empty: the kernel's choice, the Lightning. Written as `BUS=` in `/etc/opt/sp1/ub`. |
| `kernel_ttram` | `yes` | `yes` or `no`. Written as `KTT=` in `/etc/opt/sp1/ktt`: whether the kernel's code is copied to TT-RAM at the end of boot. |
| `prebuilt` | empty | *(advanced)* A release bundle's prebuilt loader and modules. |

**Needs** nothing. **Live update** yes (asks for a reboot).

**Settings** `/etc/opt/sp1/ub` and `/etc/opt/sp1/ktt`, by hand (`ub(4)`,
`ktt(4)`); `ubtool start BUS` switches the USB card on a running system.

**Tried on** As the description states: `ide` is untested on real hardware;
`acsi` reads and writes on one real TT with an UltraSatan, and a System V
filesystem on an ACSI disk has only run in Hatari; `ktt` was measured on
one real TT and needs TT-RAM and the tuning feature's "TT-RAM first". The
change text says USB sticks read at 81 KB/s on a Lightning VME on a real
TT.

## games - NetHack, the city games, the BSD games (version 2)

Installs the game packages of the asv-games project with `pkgadd`: NetHack,
ttycity and vtcity (Micropolis), and the BSD terminal games. The games are
AMIX programs. With x11, each package puts its games in the panel's Games
drawer.

**Installs** Each chosen package under `/opt/NAME` (for example
`/opt/nethack`), and the directory `/etc/X11/ttpanel.d` for their panel
entries. An older patcher's files under `/home/sp1/opt` are moved over.
The games themselves are third-party programs with their own
documentation.

**Options**

| Option | Default | Meaning |
|---|---|---|
| `nethack` | `yes` | Install NetHack. |
| `city` | `yes` | Install ttycity and vtcity. |
| `bsdgames` | `yes` | Install the BSD games. |
| `dist` | a folder on the PC | *(advanced)* Folder with the game packages. |

At least one of the three must be `yes`.

**Needs** amx, optfs. **Live update** yes. **Settings** none. `pkgrm`
removes a package.

**Tried on** Nothing stated.

## ident - build identity (version 2)

Writes `/etc/opt/sp1/build`: when the image was built, the features it was
built with, and the base system's `uname`. It is also the smallest test of
the in-system install path.

**Installs** `/etc/opt/sp1/build`. It removes an older `/etc/asvbuild`.

**Options** none. **Needs** nothing. **Live update** yes. **Settings**
none.

## ircii - ircII with TLS (version 2)

Installs ircII, the IRC client, built with TLS through Manx's network
core, and xirc, sp1's Motif window for it. It uses Manx's certificate store
and random seed: run `manxtrust seed` once before the first TLS connection.

**Installs**

- `/opt/ircii` (unpacked from a tar; `bin/ircbug` is left out), with
  `/opt/sp1/bin/irc` a link to `/opt/ircii/bin/irc`.
- `/opt/ircii/bin/xirc`, linked from `/opt/sp1/bin/xirc`. It uses the
  system's own Motif 1.1.1. Since version 2 it shows the conversation in
  colour with a status bar and short commands in the manner of BitchX
  (`/bhelp` in its window lists them).
- If X11R6.3 is installed: `/etc/X11/ttpanel.d/net.irc`, an "IRC chat"
  button in the panel's Internet drawer that starts xirc.

**Options**

| Option | Default | Meaning |
|---|---|---|
| `dist` | a folder on the PC | *(advanced)* ircII's installed tree for Atari System V. |

**Needs** net, amx, optfs, manx. **Live update** yes.

**Settings** xirc keeps the nick and server in `~/.xircrc` (see `xirc(1)`).

**Tried on** The description says the TLS handshake takes 2 to 20 seconds
on a 68030.

## kernel-ttram - Kernel: all the TT-RAM (version 1)

Lifts the kernel's ceiling of about 128 MB of TT-RAM: the per-page
structures move from ST-RAM to TT-RAM. Needed for a TT with 256 MB. The
kernel's memory probe is also made to write and read back, so a board that
answers past its real size is sized right.

**Installs** Nothing new. The PC patches `/boot/KERNEL`, `/boot/PLATFORM`,
`/stand/unix` and `/stand/mUNIX` (where present) in the image
(`kernel/patch-ttram.py`).

**Options**

| Option | Default | Meaning |
|---|---|---|
| `ttram_mb` | `256` | The most TT-RAM the probe looks for, in MB: 256, 128, 64 or 32. 256 suits any board. |

**Needs** nothing. **Live update** no (new image only). **Settings** none.

**Tried on** The description says: not for a TT with no TT-RAM at all; the
patched kernel does not boot without it.

## login - X or text login, serial terminal (version 1)

Chooses where the system ends up after booting, and can put a login on one
of the TT's serial ports. It also stops the stock X login screen from
holding the X server to itself.

**Installs** No programs. It edits:

- `/etc/inittab`: the `initdefault` run level (4 for `start=x`, 2 for
  `start=text`), and with a serial port a line `sl:234:respawn:` that runs
  `ttymon` on `/dev/term/<port>`.
- `/usr/lib/X11/xdm/xdm-config` (the stock xdm's): adds
  `DisplayManager*grabServer: false` if no grabServer line is there.

**Options**

| Option | Default | Meaning |
|---|---|---|
| `start` | `x` | `x`: the X login screen (run level 4). `text`: the console login (run level 2). |
| `serial` | `off` | `off`, `modem1`, `modem2`, `serial1` or `serial2`: a login on `/dev/term/m1`, `m2`, `s1` or `s2`. |
| `speed` | `9600` | Serial speed: 9600, 19200, 4800, 2400 or 1200. Used only with a serial port. |

**Needs** nothing. **Live update** yes.

**Settings** `/etc/inittab`, by hand.

**Tried on** Nothing stated.

## manx - Manx web browser and mail (version 2)

Installs Manx, a web browser for old Unix machines, with its mail programs
and a bundle of certificate authorities for HTTPS. The programs are AMIX
programs and have their own documentation.

**Installs**

- In `/opt/manx/bin`, each linked from `/opt/sp1/bin`: `manx` and
  `manxtrust` (always), and `manxmail`, `ufetch`, `t425wipe`, `xmanx`,
  `xmanxmail` where the Manx build has them.
- `/opt/manx/share/cacert.pem`; `/etc/opt/sp1/profile` sets `MANX_CAFILE`
  to it.
- With `xmanx` and X11R6.3 installed: `/etc/X11/ttpanel.d/net.manx`, an
  Internet drawer with a Web browser button and a Mail button
  (`xmanxmail`, or `manxmail` in a terminal through
  `/opt/manx/bin/mailwin`).
- Where `/dev/link1` exists and the Manx build has it:
  `/etc/rc2.d/S04t425wipe`, which runs `t425wipe` at boot.

**Options**

| Option | Default | Meaning |
|---|---|---|
| `dist` | a folder on the PC | *(advanced)* Folder with Manx's programs for Atari System V. |
| `cafile` | empty | *(advanced)* Certificate bundle. Empty: `cacert.pem` beside the programs, or the PC's own. |

**Needs** amx, optfs. **Live update** yes. **Settings** none of ours.

**Tried on** Nothing stated.

## motif - Motif 2.3.8 (version 2)

Installs Open Motif 2.3.8 as the AMIX package from pkg.amigaux.org with
`apkg install motif` (about 35 MB downloaded during the build). The login
screen's Motif entry then starts its mwm instead of the stock OSF/Motif
1.1.1 one, which stays and is used again if the package is removed.

**Installs** The package, in `/opt/amix`. It checks that
`/opt/amix/X11R6/bin/mwm`, `/opt/amix/X11R6/lib/libXm.so.4` and x11's
`/opt/sp1/lib/mwm` are there. No files of sp1's own.

**Options** none.

**Needs** apkg, x11. **Live update** yes; the new X programs start at the next boot.

**Settings** `mwmcolour colour|mono` (from x11) covers this mwm too.

**Tried on** Nothing stated.

## net - network set-up (version 6)

Sets the host name and the address (from DHCP, or fixed), registers inetd
so that telnet, ftp and rsh come in, and installs a boot script that brings
up every network card that answers. `netsetup` on the installed system
changes any of it later.

**Installs**

- `/opt/sp1/bin/netsetup` and a copy in `/etc/opt/sp1/boot`.
- `/etc/opt/sp1/boot/dhcpc`, sp1's DHCP client, and `/etc/init.d/dhcpc`,
  linked as `/etc/rc2.d/S68dhcpc` and `S71dhcpc` (installed in both modes,
  so that `netsetup dhcp` can turn it on).
- `/etc/init.d/netcard`, linked as `/etc/rc2.d/S06netcard`, and
  `/etc/inet/netcard.conf` (first written as `auto`). It keeps masters of
  the stock files as `/etc/inet/strcf.net` and `/etc/inet/rc.inet.net`,
  and the stock `rc.inet` as `rc.inet.pre-net`.
- `/etc/init.d/rwhod`, linked as `/etc/rc0.d/K68rwhod`: stops `in.rwhod`
  before the network goes at shutdown.
- `/etc/nodename` and the loopback transports' hosts files get the host
  name; the base image's own name and "gateway" lines leave the hosts file.
- inetd in `/etc/saf/_sactab`.
- `root_login=yes` comments out the `CONSOLE=` line in
  `/etc/default/login`; `no` puts it back.

The build reboots after this feature, so that later features have the
network.

**Options**

| Option | Default | Meaning |
|---|---|---|
| `hostname` | `asv` | Host name: letters, digits and `-`. |
| `mode` | `dhcp` | `dhcp` or `static`. |
| `ip` | empty | Fixed address (static only; required). |
| `netmask` | `255.255.255.0` | Netmask (static only; required). |
| `gateway` | empty | Gateway (static only; may be empty). |
| `dns` | empty | Name server (static only; may be empty). |
| `root_login` | `yes` | `yes` or `no`: root may log in over the network. |
| `dhcpc` | empty | *(advanced)* A prebuilt dhcpc. Empty: built on the PC. |

**Needs** drivers. **Live update** yes.

**Settings** `/etc/nodename`, `/etc/inet/hosts`, `/etc/inet/hosts.net`,
`/etc/inet/rc.inet`, `/etc/inet/rc.inet.net`, `/etc/inet/dhcpc.mode`,
`/etc/inet/dhcpc.dev`, `/etc/inet/netcard.conf`, `/etc/resolv.conf`,
`/etc/default/login`, `/etc/net/ticlts/hosts`, `/etc/net/ticots/hosts`,
`/etc/net/ticotsord/hosts`. Change the address, mode and host name with
`netsetup`; edit `netcard.conf` by hand (`netcardconf(4)`).

**Tried on** The cards named are a SidecarTridge running MD/Net, NetUSBee,
DaynaPORT (BlueSCSI, ZuluSCSI) and Riebl. The feature text states no
hardware test results.

## optfs - bigger system disk, /opt on its own filesystem (version 1)

Makes the system disk image bigger and gives the new room to `/opt` as a
filesystem of its own. The stock disk is 1 GB with little room on `/`.
`size=2` makes a 3 GB image, which still fits an SD card formatted as
FAT32.

**Installs**

- On the PC: the image is made longer and slice 7 is added to the disk
  label. An image without the stock ASV label is refused; a disk that
  already has slice 7 is left as it is.
- A ufs filesystem on `/dev/dsk/c0d0s7`, what `/opt` held before copied
  onto it, and a line for `/opt` in `/etc/vfstab`. The build reboots
  afterwards.

**Options**

| Option | Default | Meaning |
|---|---|---|
| `size` | `2` | Room for `/opt` in GB: 1 or 2 (2 is 2047 MB, the most a slice can be). |

**Needs** nothing. **Live update** no (new image only). **Settings** none.

**Tried on** The source says: checked in Hatari on the ultimate image
(boots, mkfs, mount, fsck clean).

## pcfs - TOS partitions (FAT, read and write) (version 5)

Adds pcfs, a FAT12/16/32 filesystem in the kernel, so the TOS side of a
disk or a USB stick can be used from Unix:
`mount -F pcfs /dev/dsk/c1d0sf /tos`. A mount is read-only unless `-o rw`
is given. `fsck -F pcfs` checks a volume and with `-y` repairs it.

**Installs**

- `/boot/PCFS` with `INCLUDE:PCFS` in `/stand/system`; the kernel is
  relinked and the filesystem is there from the next boot.
- `mount` and `fsck` in `/usr/lib/fs/pcfs` and `/etc/fs/pcfs`.
- The directory `/tos`.

**Options**

| Option | Default | Meaning |
|---|---|---|
| `build` | a folder on the PC | *(advanced)* The built `driver-pcfs` folder. |

**Needs** nothing. **Live update** yes (asks for a reboot). **Settings**
none.

**Tried on** The change text says: on a real TT a file on the TOS disk
reads three and a half times as fast as before version 4, and a 16 GB USB
stick no longer freezes `df`.

## rsync - rsync (version 2)

Installs rsync 3.4.1 as a static program. It copies files to and from
other machines, over `rsync://` or through ssh. It is not set up as a
daemon. rsync is third-party and has its own documentation.

**Installs** `/opt/rsync/bin/rsync`, linked from `/opt/sp1/bin/rsync`.

**Options**

| Option | Default | Meaning |
|---|---|---|
| `rsync` | a path on the PC | *(advanced)* The built rsync program. |

**Needs** net. **Live update** yes. **Settings** none.

## ssh - SSH server (Dropbear) (version 4)

Installs Dropbear, started by inetd: logins with a key in
`~/.ssh/authorized_keys`, ptys and `scp -O`. There is no `/dev/urandom`,
so a seed file made on the PC for each image carries the random pool from
one connection to the next. Every session, a remote command's too, gets
the time zone from `/etc/TIMEZONE`. Dropbear is third-party and has its own
documentation.

**Installs**

- `dropbear`, `dropbearkey`, `dbclient`, `scp` in `/opt/dropbear/bin`,
  each linked from `/opt/sp1/bin`.
- `/etc/opt/dropbear` (mode 700) with `random-seed` and an Ed25519 host
  key, made at install if there is none. An older `/etc/dropbear` is moved
  there.
- An `ssh` line in `/etc/inet/services` (only if there is none yet) and in
  `/etc/inet/inetd.conf`.

**Options**

| Option | Default | Meaning |
|---|---|---|
| `port` | `22` | The port, a number: the `ssh` line in `/etc/inet/services`. A re-install with another port moves the line, and a running `inetd` reads it at once. |
| `dropbear` | a folder on the PC | *(advanced)* The Dropbear build. |

**Needs** net, amx. **Live update** yes.

**Settings** `/etc/inet/services` (the port; a live update keeps yours,
see `asvsettings`) and `/etc/inet/inetd.conf`, by hand. The users feature
installs public keys.

**Tried on** The description says: a key login takes about 25 s on a
32 MHz 68030; password logins are not tried yet; `dbclient` on ASV does
not work yet; logins are not in utmp.

## startup - a quicker boot, a clean power-off (version 3)

Leaves out work the stock boot scripts do for nothing. Measured in Hatari at
the TT's speed on an all-features system, the boot scripts finish in 69 s
after the kernel starts where they took 94 s (this feature together with the
`net` feature's quicker card detection).

**Installs** Nothing new. Five stock scripts are changed, and each is kept
beside itself as `NAME.pre-sp1`. A script that is not the stock one is left
alone.

- `/etc/init.d/sysetup`: no longer deletes `/etc/ps_data` at every boot. `ps`
  makes that file again by itself when `/dev` or `/etc/passwd` is newer than
  it; making it takes 5.7 s.
- `/etc/init.d/nfs` (S22nfs in run levels 3 and 4): starts the four `nfsd`,
  four `biod`, `mountd`, `statd` and `lockd` only when `/etc/dfs/dfstab`
  shares something or `/etc/vfstab` has an `nfs` line. `sh /etc/init.d/nfs up`
  starts them by hand at any time.
- `/etc/init.d/lp` (S80lp): starts the print scheduler, `lpsched`, only when
  `/etc/lp/printers` has a printer; it takes 2 to 4 s. `/usr/lib/lpsched`
  starts it by hand.
- `/etc/sysinit`: waits 2 s, not 5, at "Press <Delete> to enter System
  Maintenance Mode".
- `/sbin/shutdown` and `/usr/sbin/shutdown`: without `-i` they now take the
  system all the way down (state 0), every disk unmounted, ready to switch
  off. Stock stops in single-user mode: it runs the stop scripts and
  `umountall` while `init` still restarts `xdm`, `sac`, `ttymon` and `inetd`,
  so `/var`, `/home` and `/opt` stay mounted, and switching off there brings
  the long disk check at the next boot. `shutdown -is` still gives
  single-user mode.

**Options**

| Option | Default | Meaning |
|---|---|---|
| `ps_cache` | `keep` | `keep`: `/etc/ps_data` stays from one boot to the next. `rebuild`: deleted at every boot, as stock. |
| `nfs` | `auto` | `auto`: the NFS processes start only when NFS is used. `always`: at every boot, as stock. |
| `lp` | `auto` | `auto`: the print scheduler starts only when a printer is set up. `always`: at every boot, as stock. |
| `maint_wait` | `2` | Seconds the boot waits for <Delete> (System Maintenance Mode): `1`, `2`, `3` or `5` (stock). |
| `shutdown` | `off` | What `shutdown` without `-i` does. `off`: all the way down, ready to switch off. `single`: single-user mode, as stock. |

**Needs** nothing. **Live update** yes. **Settings** none; to go back, set the
options to `rebuild`, `always`, `5` and `single`, or copy the `.pre-sp1`
files back.

**Tried on** Hatari: an all-features image, by live update, three timed
boots; the network still came up. Plain `shutdown -y -g0` from the login
screen, then power off: stock, the next boot checked the disks for ten
minutes; with `shutdown=off`, a normal boot. Not run on a real TT, and not on
a system that shares or mounts over NFS.

## tmod - MOD player (version 2)

Installs `tmod`, which plays ProTracker modules through `/dev/audio`, the
TT's DMA sound: `tmod song.mod`.

**Installs** `/opt/sp1/bin/tmod`.

**Options**

| Option | Default | Meaning |
|---|---|---|
| `tmod` | a path on the PC | *(advanced)* The built tmod program. |

**Needs** drivers (for `/dev/audio`). **Live update** yes. **Settings**
none.

**Tried on** The description says it plays 12.5 kHz mono in Hatari without
a dropout, and that on a real TT 4 channels at 25 kHz stereo were measured
at about 40% of the CPU.

## tosrun - TOS and GEM programs on Unix (version 2)

Installs `tosrun`, which runs an Atari TOS program as an ordinary Unix
process: `tosrun PROGRAM.TTP arguments`. With X11R6.3 (the x11 feature),
GEM programs run too, each GEM window an X window of its own.

**Installs**

- `/opt/sp1/bin/tosrun` and `/opt/sp1/bin/tosgem`.
- Bitstream outline fonts with their copyright notice in
  `/opt/sp1/lib/fonts/Speedo` (`fonts.dir` is a copy of `fonts.scale`).

The install prints a note if X11R6.3 is not there yet.

**Options**

| Option | Default | Meaning |
|---|---|---|
| `tosrun` | a folder on the PC | *(advanced)* The tosrun build. |
| `fonts` | a folder on the PC | *(advanced)* The Speedo fonts from the X11R6.3 sources. |

**Needs** nothing (`feature.json` has no `requires`). GEM programs need
x11. **Live update** yes. **Settings** none.

**Tried on** The description says it was made and tested with AtariWorks
1.207, which is not included; other GEM programs are untested and
printing is not there yet.

## tuning - a faster system (version 1)

Small changes to the kernel and the boot loader that make the same system
quicker. All of it is done on the PC, in the image.

**Installs** Nothing new. The PC patches the kernel objects in `/boot`,
`/stand/unix` and `/stand/mUNIX` (`kernel/patch-tune.py`), and one byte of
the boot loader.

**Options**

| Option | Default | Meaning |
|---|---|---|
| `ttram_first` | `yes` | `yes`: the kernel hands out TT-RAM before ST-RAM. `no`: unchanged. |
| `tty_buffer` | `512` | `512`: terminal output goes down in 512-byte blocks. `64`: unchanged (the stock size). |
| `loader_wait` | `5` | Seconds the boot loader waits for a key: 3, 5, 10 or 20. 20 is the stock value and changes nothing. |

**Needs** nothing. **Live update** no (new image only). **Settings** none.

**Tried on** The description says "TT-RAM first" needs TT-RAM to gain
anything and is harmless without.

## users - passwords and a user account (version 3)

Sets the root password and adds an account of your own. A stock image lets
anyone in: root, croot, kroot, setup and guest have no password. The
passwords are hashed on the PC with DES crypt, and only the hash goes into
the image. DES crypt uses only a password's first 8 characters.

**Installs**

- Password hashes in `/etc/shadow`: `root_password` for root, croot, kroot
  and setup; `guest=lock` locks guest.
- The account `user` (`useradd`, group 1, home `/home/<user>`), with its
  password and, with `ssh_key`, `~/.ssh/authorized_keys`. `root_ssh_key`
  does the same for root.
- `/etc/opt/sp1/boot/maint`, and `/etc/sysinit` changed to run it in place
  of `/etc/sulogin` (the stock file is kept as `/etc/sysinit.pre-sp1`). In
  System Maintenance Mode, where only the root filesystem is mounted, it
  gives root `/sbin/sh` for that session if root's own shell is not there.
- With `root_home=/root`, as the last step of the build: `/root` is made,
  the dot-files move there from `/`, and root, croot and kroot get `/root`
  as home.

**Options**

| Option | Default | Meaning |
|---|---|---|
| `root_password` | empty | Password for root, croot, kroot and setup. Empty: left as they are. Not saved by the patcher's window. |
| `guest` | `lock` | `lock` or `keep`. |
| `user` | empty | Login name of the new account: 1 to 8 lower-case letters, digits or `_`, starting with a letter. |
| `user_password` | empty | Its password. Empty: left without one. |
| `full_name` | empty | Its full name (no `:`). |
| `shell` | `/sbin/sh` | Its shell: `/sbin/sh`, `/bin/ksh` or `/bin/csh`. |
| `ssh_key` | empty | An OpenSSH public key line for the new account. |
| `root_ssh_key` | empty | *(advanced)* An OpenSSH public key line for root. |
| `root_home` | `/` | `/` or `/root`. |

**Needs** nothing. **Live update** yes.

**Settings** none listed; change passwords afterwards with the system's
own `passwd`.

**Tried on** Nothing stated.

## x11 - X11R6.3 on the ATW800/2 or a Nova/Mach64 (version 23)

Installs sp1's X11R6.3 tree with the Xatw server for the ATW800/2 graphics
card, XView/OpenWindows, xdm with a session chooser, the front panel and
the screen tools. At boot the system looks for the card: with an ATW800/2,
xdm runs on Xatw; without it but with a Nova card with an ATI Mach64 GX,
xdm runs on Xnova in 256 colours; without those but with a TKR Crazy
Dots II (Tseng ET4000), xdm runs on Xcd2 in 256 colours; with none, the
stock xdm runs as before.

**Installs**

- The trees `/opt/X11R6` and `/opt/openwin`, with links `/usr/x11r6` and
  `/usr/openwin`. A live update keeps trees that are already there.
- In `/usr/x11r6/bin`: `Xatw`, `Xnova` and `Xcd2` (where the release has
  them),
  `atwconf`, `ttpanel`, `ttlogout`, `usbconf` and `xmatrix` (where the
  release has them), `jwm`.
- In `/opt/sp1/bin`: `setwm`, `atwkbd`, `mwmcolour`.
- "Log out..." (the `ttlogout` dialog: log out, restart, shut down) in the
  root menus: in `/usr/openwin/lib/openwin-menu` for OpenLook, in twm's and
  JWM's menu files, and for Motif in `~/.mwmrc-sp1`, a copy of your
  `~/.mwmrc` (or of mwm's own menus) with the entry, made at each login.
- xdm's files in `/usr/x11r6/lib/X11/xdm`: `Xservers`, `xdm-config`,
  `Xaccess`, `Xstartup`, `Xreset`, `Xsetup_0`, `Xsession`, `wmchooser`.
- `/etc/X11/wms` (lines other packages added are kept), `/etc/X11/wm`
  (the default session), `/etc/X11/saver`, `/etc/X11/ttpanelrc` (only if
  there is none) and the directory `/etc/X11/ttpanel.d`, with
  `system.usb` when usbconf is installed.
- `system.twmrc` and `system.jwmrc`; the stock `/etc/skel/.twmrc` is moved
  to `/opt/sp1/lib/twmrc.stock`.
- `/opt/sp1/lib/mwm` (starts Motif 2.3.8's mwm if installed, else the
  stock one) and `/opt/sp1/lib/app-defaults/Mwm.colour`, `Mwm.mono`,
  `Mwm`.
- `/etc/opt/sp1/boot/xdm` and `/etc/opt/sp1/boot/console`, started from
  `/etc/inittab` (the `xd` line is replaced, a `cx` line is added).
- `/etc/init.d/atw`, linked as `/etc/rc2.d/S06atw`: at boot it writes
  `yes` or `no` to `/etc/opt/sp1/atw800` and `/etc/opt/sp1/nova`.
- `/etc/init.d/xquiet`, linked as `/etc/rc0.d/K67xquiet`: at shutdown and
  restart it ends the running programs (SIGTERM, up to 15 s, then SIGKILL)
  before `K69inet` takes the network down. X programs here reach the server
  over TCP, and one still running when the network goes hangs with its files
  open: CDE's window manager did, and the next boot then checked all of
  `/opt`.

**Options**

| Option | Default | Meaning |
|---|---|---|
| `default_wm` | `olvwm-panel` | The session a new user gets: `olvwm-panel`, `olvwm`, `twm`, `jwm` or `mwm`. Written to `/etc/X11/wm`. |
| `panel` | `yes` | `no` leaves the "OpenLook + panel" session out of `/etc/X11/wms`; a default of `olvwm-panel` then becomes `olvwm`. |
| `mwm_colour` | `yes` | `yes`: mwm gets sp1's colour resources. `no`: the stock monochrome file. |
| `mode` | `1024x768` | Screen size in 256 colours, written into `Xservers`: 1024x768, 640x480, 800x600, 1280x1024, 1280x768, 1280x800, 1440x900, 1680x1050, 1280x720, 1360x768 or 1600x900. |
| `saver` | `matrix` | `matrix` or `blank`. Written to `/etc/X11/saver`. Becomes `blank` if the release has no xmatrix. |
| `saver_minutes` | `10` | Idle minutes before the saver starts, 1 to 600. Written to `/etc/X11/saver` as its second line, in seconds. |
| `remote_login` | `no` | `yes` turns on XDMCP (port 177) and lets any host ask for a login box. Unencrypted. |
| `rel` | a folder on the PC | *(advanced)* The release folder with the X trees and programs. |

**Needs** drivers, optfs. **Live update** yes; the new X programs start at the next boot.

**Settings** `/usr/x11r6/lib/X11/xdm/Xservers` (change with `atwconf`),
`/etc/X11/saver` (by hand: line 1 `matrix` or `blank`, line 2 seconds), `/etc/X11/wm` (`setwm -d NAME`),
`/opt/sp1/lib/app-defaults/Mwm` (`mwmcolour colour|mono`, or a file of your
own). Also `/etc/X11/ttpanelrc` and `~/.ttpanelrc` (by hand or from the
panel's menu).

**Tried on** As the description and change text state: the wide modes are
not yet tried on a real ATW800/2; Xnova runs on one real Nova/Mach64 card
so far, where a 4:3 picture can sit off-centre on a 16:9 panel, and its
widescreen modes, and the ones from 1280x1024 up that a card with 2 or
4 MB of video memory gets, are untested on a real card; on a Nova a mode
Xnova does not have, or the card's memory is too small for, becomes
1024x768, and so does 1280x768, a Nova mode, on an
ATW800/2; USB sticks and the X-56 were checked on a real
TT through the Lightning VME (usbconf).
