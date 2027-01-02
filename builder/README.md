# builder - the sp1 patcher

Builds an Atari System V disk image from a base image and the features
you pick, so a user assembles their own system instead of taking the
whole sp1 card: only the kernel memory fix, or that plus the DaynaPORT
driver, or everything.

    python3 asvbuild.py --list
    python3 asvbuild.py --base asv-vanilla-runtime.img --out mytt.img \
        --features kernel-ttram --set kernel-ttram.ttram_mb=256

Or in a window (Qt, through PySide6: `pip install PySide6`, or the
system's pyside6 package):

    python3 asvgui.py

It lists the features with their descriptions, ticks the ones a pick
needs (greyed, with a tooltip saying why), offers each option as a
drop-down where feature.json lists `choices` (with `labels` for the
names; `advanced` options, paths to build inputs, are tucked away), and
runs asvbuild.py with the build's log in the window. The command line it
runs is shown, so the same image can be built again from a terminal. It
remembers the last picks in `asv-patcher.ini` (in a release bundle's own
folder; under the user's settings folder for a source tree), never
passwords, and never paths into a bundle.

On Linux, Hatari runs hidden in an Xvfb (xvfb-run) if there is one; on a
Mac or Windows "hidden" means SDL's dummy video driver. Hatari has to be
our fork with SCSI networking (github slaapliedje/hatari, branch tt-dev),
built for that system with libslirp; the TOS 3.06 ROM is your own.

## The release bundle

    python3 mkbundle.py --out DIR --platform linux-x86_64 --hatari HATARI-DIR --zip

makes a folder (and zip) that builds images on a computer with only
Python: the patcher, the few sp1 files its steps read, every feature's
prebuilt payload in builder/bundle/ (the drivers and amx modules, dhcpc,
amixify, the apkg packages, Dropbear, the X11 trees and Xatw), Hatari for
that system, the licences, and a MANIFEST.json with the sp1, Dropbear and
Hatari versions and every file's SHA-256. When asvbuild.py finds
bundle/MANIFEST.json beside itself, each feature.json's "bundle" map points
options at the prebuilt files and nothing is compiled.

The drivers and amx modules are the same whichever kernel their export
list came from (they link on ASV at load time), so one build serves every
base image. AMIX 2.1's libraries are Commodore's and never in the bundle:
with amx_tar empty, the amx step fetches core-2.1.pkg from pkg.amigaux.org
(MD5-checked against the catalog, cached in ~/.cache/asv-patcher) and makes
amx.tar on the user's computer with amix/amxtar.py.

The base image is left untouched; `--out` is a copy with the features
applied. The build log and the files each feature worked on are in
`--out`.work/.

## Looking inside an image

`asvinspect.py` (the window's "Inspect an image..." button) reads an
image, or the HD0.bin in an SD card folder, from the host without
booting it: the record of installed features (`/etc/opt/sp1/features`,
or the older `/etc/asvfeatures`) against this patcher's versions with
the changes in between, the file systems, `/etc/nodename`, root's home,
users, `/etc/vfstab`'s mounts, the default run level and whether the
loader is the stock one or diskboot's. It opens the image read-only.
`--json` gives the same for the window.

    python3 asvinspect.py ../../asv-release/out/HD0.bin

## Documentation on the system

`man/man1` and `man/man4` hold a manual page for every command and
settings file the features add (`sp1.1` is the list); `man/mkcat.sh`
formats them into `cat1`, `cat4` with the PC's groff, and both go into
every payload: run.sh installs them in `/opt/sp1/man`, adds that to
`MANPATH` in `/etc/opt/sp1/profile`, and on a system with no man
command installs a small one that shows the formatted pages. A new
command needs its page (and `sh man/mkcat.sh`) in the same commit.
`FEATURES.md` describes each feature for its user; a feature.json's
`"help"` map gives each option's tooltip in the window.

## Updating a running system

`asvlive.py` (the window's "Update a running ASV..." button) adds
features to an ASV that is already running on the network, or updates
the ones it has, without building a new image:

    python3 asvlive.py --host tt --list
    python3 asvlive.py --host tt --features clock,rsync --reboot

It logs in as root by telnet (root's password from `--password`,
`--ask-password` or `$ASV_LIVE_PASSWORD`), reads the system's record of
what the patcher installed (`/etc/opt/sp1/features`), and lists each
feature's installed and available version with the changes in between
(feature.json's `changes`). For the features picked, and what they need
that is missing or older, it runs the host steps here (a file they read
from the system is fetched), sends the same payload a build would use by
FTP, and runs `guest/run.sh` there with `LIVE=1`, in the background, its
log in `/var/opt/sp1/update/log`. In that mode a reboot a feature asks for
is left to asvlive: with `--reboot` it reboots the system, waits for it
and carries on; without, it says so. `cp` in the install scripts then
replaces a program file instead of writing into it, so a running copy
is not disturbed. Features with `"live_stop_x": true` (x11, motif, cde)
change X's own files: X keeps running meanwhile, and in run level 4 the
update ends with a reboot (`--reboot`) or says that one is needed. (Up to
1.8 it went to run level 3 and back; a system whose network does not
survive that switch was cut off in the middle.) The payload goes by FTP,
passive then active, then through the telnet session itself; `--scp`
sends it with scp instead, for a system with the ssh feature and your
key, when a firewall on the PC stops FTP.

**Settings are the owner's.** `guest/run.sh` records the options each
feature was installed with (no secrets, no paths on the PC) in
`/etc/opt/sp1/options/FEATURE`, at every build and update; an update
starts from those for every option not given with `--set`. A feature's
`"settings"` in feature.json lists the files its install.sh writes that
an owner changes later (by hand, or with netsetup, atwconf, setwm). On
an update of a feature the system already has, run.sh copies them before
install.sh runs; the ones that differ afterwards are put back as they
were, the patcher's version is kept beside them in
`/etc/opt/sp1/settings/FEATURE` (`%etc%nodename.yours`, `.new`, `list`,
`now`), and the diff goes into the log: what dpkg does with a changed
configuration file. `asvsettings` on the system (list, `diff`, `keep`,
`defaults`, `forget`) switches a feature's files between the two.
A feature's `config` list (and `/etc/opt/sp1/profile`, which run.sh
writes) is for files the patcher itself revises from version to version:
there "kept as it was" would hold back every later fix. run.sh keeps each
as it last wrote it in `/etc/opt/sp1/pristine/FEATURE`; an update
replaces a file that still matches, keeps one that was edited and writes
the new one as `FILE.new` (rpm's .rpmnew), and with no copy to compare
with, or with `--settings defaults`, installs the new one and saves the
old as `FILE.old` (rpm's .rpmsave).
`asvlive.py --settings ask|keep|defaults`: `ask`, the default at a
terminal, asks per feature after the run; `keep` is the default
otherwise; `defaults` leaves the patcher's in place and keeps the
owner's beside them. The window asks before it starts. A feature whose
install.sh writes a file an owner may change must list it in
`"settings"`.

What cannot come this way is marked `"live": false` in its feature.json:
the features that change the disk itself (optfs, datadisk, bootmenu)
or patch the kernel files from the host (kernel-ttram, tuning).

FTP is tried in passive mode, then active; where it cannot log in (ASV's
ftpd refuses an empty password, which a stock system's root has) or get
a data connection, the files go through the telnet session uuencoded,
about four times slower. Telnet and FTP send the password in the clear.

## Base images

Any ASV image whose root is UFS and whose /stand is BFS: tenox's vanilla
Production 1.0 + 1.1-06 images (osarchive) and the sp1 card. The file
systems are found by their magic numbers (asvlib.scan), not by the
partition table.

## Features

One directory each under features/:

- `feature.json`: title, description, `requires` (other features),
  `options` with their defaults (`--set feature.option=value` overrides).
- `host.py`: `run(img, work, log, **options)`, run on the PC with
  `asvlib.Image` (root UFS and /stand BFS read; same-size in-place
  writes). For patches that change bytes, not files.
- `install.sh` (and `payload/`): run inside ASV under Hatari, once, as
  root. guestrun.py swaps a hook into /etc/rc2.d/S75rpc, passes the
  payload as a tar on SCSI 2 (unpacked under /home/rel) and reads the
  log and the BUILD DONE / FAILED marker from SCSI 3; S75rpc is put back
  afterwards whatever happens. A feature that touches $STATE/reboot gets
  a reboot before the next one runs. The script's exit status is its
  last command's (end with `exit 0`).

Features (`asvbuild.py --list` for options; all verified on tenox's
vanilla 1.1-06 runtime image in Hatari):

- `kernel-ttram`: the ~128 MB RAM ceiling lifted; 4 MB ST + 256 MB TT
  boots where the stock kernel reset-looped.
- `ident`: /etc/opt/sp1/build, the features and date of the build.
- `check`: `asvcheck`, which says in plain words why there is no network,
  why the clock is wrong or X is in another mode, and changes nothing.

Where the features put their files (patcher 1.5 on): the System V ABI's
places for add-on software, so that the stock system stays as it was.

- `/opt/sp1/bin`: sp1's own tools (mdstat, idestat, acsistat, ubtool,
  setwm, atwkbd, mwmcolour) and a link to every program of the other
  packages below. It is the one directory added to the PATH:
  `/etc/opt/sp1/profile` does that, read by `/etc/profile` and by the X
  session.
- `/opt/NAME`: each package of its own, `X11R6`, `openwin`, `dropbear`,
  `rsync`, `manx`, the games, `amix` (apkg's packages). `/opt` is a
  filesystem of its own (`optfs`).
- `/opt/sp1/lib`: start scripts and resources (mwm, dtwm);
  `/opt/sp1/amx`: AMIX's libraries.
- `/etc/opt/sp1`: settings (`ub`, `ktt`, `datadisk.conf`, `netusbee/`),
  what the boot found (`atw800`, `nova`), the build's record (`build`,
  `features`), and in `boot/` what init and the boot scripts run: `xdm`,
  `console`, `dhcpc`. Those are on the root filesystem on purpose, so the
  console login and the network come up even when `/opt` does not mount.
  `/etc/opt/dropbear`: the ssh host key.
- `/var/opt/sp1/amx`: the AMIX programs' login records.

What stays elsewhere, because something names the place: kernel modules
and boot scripts (`/etc/conf/mod.d`, `/etc/init.d`, `/etc/rc2.d`,
`/stand`), device nodes, `mount`'s `/usr/lib/fs/pcfs`, X's `/etc/X11`
(the session list and the panel's drawers: packages install files there),
apkg's own `/etc/apkg.conf` and `/var/apkg`, and three links: `/usr/x11r6`
and `/usr/openwin` (the X programs were built with those names) and
`/usr/amx` and `/var/amx` (written into every AMIX program in place of
`/usr/lib` and `/var/adm`, at the same length). An image from an older
patcher is moved over when a feature is installed on it again.

Every feature has a `version` and a `changes` list in its feature.json.
A build that runs steps inside ASV writes `/etc/opt/sp1/features` on the image
(name, version, patcher, date per feature; a build on top of an earlier
image keeps the other lines), whether or not `ident` is picked: it is what
a later patcher reads to know what a system has.
- `drivers`: the loadable-module loader linked into the kernel and every
  sp1 driver as a module: DaynaPORT (/dev/en0), NetUSBee Ethernet
  (/dev/nu0, nuup.sh by hand), SidecarTridge WiFi with the MD/Net
  firmware (/dev/md0; see driver-md/README.md), IDE disks
  (/dev/dsk/ide0s0...; see driver-ide/README.md), ACSI disks
  (/dev/dsk/acsi0s0...; see driver-acsi/README.md), USB on the Lightning VME or the NetUSBee
  (sticks on /dev/dsk/usbN, keyboards and mice, ubtool and its daemon),
  the ATW800/2's transputer links, sound and MIDI, and the kernel's code
  run from TT-RAM (driver-ktt, kernel_ttram=no to leave it out). A module loads at the
  first open of its device and only where its card answers, so the ones
  for absent hardware cost nothing. Option `usb_bus=lightning|netusbee`
  picks the USB card when a machine has both. The kernel relinks once, at
  the next boot.
- `net`: host name, hosts, rc.inet, resolver, inetd; DHCP (sp1's dhcpc)
  or static. /etc/init.d/netcard picks the card at every boot (SidecarTridge
  WiFi, NetUSBee, DaynaPORT, Riebl; `/etc/inet/netcard.conf` can force one) and, with none,
  says "no supported network device detected" and leaves the network on
  loopback instead of failing on en0.
- `x11`: sp1's X11R6.3 with Xatw, XView/OpenWindows, xdm and its
  session chooser (OpenLook with the front panel by default; `default_wm=`
  picks another, `panel=no` leaves the panel's session out), in /opt/X11R6 and /opt/openwin.
  `saver=matrix` (the default) shows falling green characters when the
  server's screen saver comes on, `saver=blank` the plain blank screen;
  `remote_login=yes` lets other machines' X servers ask for the login box
  (XDMCP, `X -query` the TT; unencrypted). With a Nova, Xnova also has
  1280x720, 1280x768, 1280x800 and 1360x768, and with 2 or 4 MB on the card
  1280x1024, 1440x900, 1600x900 and 1680x1050 (all untested on a real card), and
  Ctrl+Alt+F10 lends the keyboard to the console as on the ATW800/2.
- `amx`: runs AMIX 2.1 programs (the amx module, AMIX's libc in /opt/sp1/amx, reached as /usr/amx).
- `apkg`: the AMIX package client and engine from pkg.amigaux.org,
  limited to /opt/amix (on /home).
- `cde`: CDE 2.5 from pkg.amigaux.org, dtwm in xdm's chooser.
- `ssh`: Dropbear (~/dev/asv/dropbear) under inetd, Ed25519 host key.

A build with every feature takes about 15 minutes from the runtime image.
