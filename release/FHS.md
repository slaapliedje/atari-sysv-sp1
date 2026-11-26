# sp1 and the Filesystem Hierarchy Standard (draft)

Where the release puts its own files now, and where the FHS would have
them. Taken from `stage1.sh`, `stage2.sh`, `sp1hw`, `xdm.sh`, the build
scripts of what they install, and a look at the real TT running build 21.

## The rules this follows

- **The release is the distribution.** What it ships goes in `/usr` (`bin`,
  `sbin`, `lib/sp1`, `share`), settings in `/etc`, and data that changes in
  `/var`. `/usr/local` is left to the machine's owner.
- **Add-on packages go in `/opt`.** apkg already puts AMIX packages in
  `/opt/amix`, and SVR4 has `/opt`, `/etc/opt` and `/var/opt`.
- **Stock ASV stays as it is.** That covers `/stand`, `/boot` (SVR4's kernel
  objects), `/etc/rc?.d` and `/etc/init.d`, `/var/adm`, the X11R4 in
  `/usr/bin/X11` and `/usr/lib/X11`, and `/home/rootshadow`. It also covers
  what the stock image already has in `/usr/local` (gcc, g++, gdb, bison, RCS,
  kermit, spr, setfont, KrnlCnfg), which came with the image, not from us.
- **Every move leaves a symlink at the old path for one release**, so
  scripts and habits keep working. The release after that removes the links.
- **New directories:**
  - `/var/run`, emptied by a boot script at every boot
  - `/var/log`, `/var/lib`, `/etc/X11`, `/usr/share/doc`
  - `/var` is its own slice, mounted by rc2 before init starts the `xd`
    line, so xdm can read files there.

## Fix first: boot scripts run with umask 0 (done for build 23)

`/sbin/rc2` sets no umask and init's is 0. So everything the build's
stage 1 (run from a boot hook), `sp1hw` and `dhcpc` made was writable by
any user:
- `/etc/inet/dhcp.sh`, which S71dhcpc runs as root at every boot, so any
  user could get root at the next boot
- the driver objects in `/boot`, which the kernel is linked from
- the `/etc/sp1` directory itself (mode 777) and the files in it: the
  staged `strcf.new` and `rc.inet.new` become `/etc/strcf` and `rc.inet`,
  and `xdm.sh` reads `atw800`
- `/etc/resolv.conf`, `/etc/inet/hosts.net` and `/etc/inet/dhcpc.dev`
- xdm's `xdm-init.out`

The fix:
- `umask 022` in `stage1.sh`, `stage2.sh`, `sp1hw`, `dhcpc.init` and
  `xdm.sh`
- `o-w` in the boot scripts for what an older version left behind
- stage2 clears `o-w` on two files from the X trees' archive, and on two
  stock ones: the X11R4 clients' directory (777, and a root X session runs
  those programs) and `/usr/sbin/bootpref` (777)
- `swapfile.init`, `ub.init` and `S99ttntp` make no files, and xdm sets
  umask 022 itself, so X sessions were never affected

The smoke test lists every world-writable file and fails if one is ours.
The stock image's own (spool directories, lost+found, logs from stock
daemons, `/etc/rmtab`, `/etc/sm`) are listed, not changed.

## Programs: `/usr/local` -> `/usr`

| now | FHS | what has to change |
|---|---|---|
| `/usr/local/bin/bash` | `/usr/bin/bash` | `/etc/shells`, `Xsession`'s SHELL test |
| `/usr/local/bin/vim`, `/usr/local/share/vim` | `/usr/bin/vim`, `/usr/share/vim` | rebuild with prefix `/usr` (the runtime path is compiled in) |
| `/usr/local/bin/nano`, `/usr/local/share/nano`, `/usr/local/etc/nanorc` | `/usr/bin/nano`, `/usr/share/nano`, `/etc/nanorc` | rebuild (prefix, sysconfdir) |
| `/usr/local/bin/m*` (mtools, 25 programs), `/usr/local/etc/mtools.conf` | `/usr/bin`, `/etc/mtools.conf` | rebuild (sysconfdir) |
| `/usr/local/bin/rsync` | `/usr/bin/rsync` | `rsync/install.sh` |
| `/usr/local/bin/ttntp` | `/usr/sbin/ttntp` | `S99ttntp` |
| `/usr/local/bin/dhcpc` | `/usr/sbin/dhcpc` | `dhcpc.init`, `dhcpc/install.sh`, `sp1hw` |
| `/usr/local/bin/setboot`, `tprobe` | `/usr/sbin` | `sp1hw`, `mktests.sh` |
| `/usr/local/bin/xatwrun` | `/usr/x11r6/bin/xatwrun` | it starts a second Xatw, so it sits with X |
| `/usr/local/lib/sp1/xdm` | `/usr/lib/sp1/xdm` | the inittab `xd` line, `sp1hw`, stage2 |
| `/usr/local/lib/sp1/tests/*` | `/usr/lib/sp1/tests/` | `mktests.sh`, `atwtest.sh` |
| `/usr/local/lib/sp1/tests/README` | `/usr/share/doc/sp1/tests.README` | stage2 |
| `/usr/local/lib/netusbee/` (`nuup.sh`, `strcf.nu`) | `/usr/lib/sp1/netusbee/` | stage2, the NetUSBee docs |
| `/usr/local/share/manx/cacert.pem` | `/usr/share/manx/cacert.pem` | `/etc/profile.manx` (MANX_CAFILE) |

These already fit and stay where they are:
- Manx (`/usr/bin/manx`, `manxmail`, `manxtrust`, `ufetch`, `t425wipe`, and
  `xmanx` in `/usr/bin/X11`)
- `/usr/bin/ubtool`

## Settings: `/etc`

| now | FHS | what has to change |
|---|---|---|
| `/usr/x11r6/lib/X11/xdm/`: `xdm-config`, `Xservers`, `Xaccess`, `Xresources`, `Xsetup_0`, `Xstartup`, `Xsession`, `xrdb-nocpp` | `/etc/X11/xdm/` | `xdm.sh` (`-config`), the paths in `xdm-config`, `atwconf` (`Xservers`, `.new`, `.prev`), stage2 |
| `.../xdm/xdm-keys` | `/etc/X11/xdm/xdm-keys` (mode 600) | `xdm-config` |

These are settings already in `/etc`, and they stay:
- `/etc/inet/sp1net`, `/etc/inet/dhcpc.dev`, `/etc/default/ub`,
  `/etc/profile.manx`, `/etc/TIMEZONE`
- `/etc/resolv.conf` and `/etc/inet/hosts.net`: dhcpc writes them, but the
  stock system reads them there

## Changing data: `/var`

| now | FHS | what has to change |
|---|---|---|
| `/etc/sp1/{atw800,boot,memory,netprobe,network,transputers}` (sp1hw's findings, rewritten at every boot) | `/var/run/sp1/` | `sp1hw`, `xdm.sh`, `cleanup.sh`, the README's `cat /etc/sp1/boot` |
| `/etc/sp1/{rc.inet.new,strcf.new}` (staged before they replace the live files) | `/var/run/sp1/` | `sp1hw` |
| `/etc/inet/dhcp.sh` (the lease's netmask and route, run at boot) | `/var/lib/dhcpc/dhcp.sh` | `dhcpc.c` (DHCPSH), `dhcpc.init` |
| `.../xdm/xdm-pid` | `/var/run/xdm.pid` | `xdm-config`, `atwconf` (it restarts X through it) |
| `.../xdm/xfuji.pid` | `/var/run/xfuji.pid` | `Xsetup_0`, `Xstartup` |
| `.../xdm/xdm-errors` | `/var/log/xdm.log` | `xdm-config`, `atwconf` (it reads the card's "atw:" line there) |
| `.../xdm/xdm-init.out` | `/var/log/xdm-init.log` | `xdm.sh`, `cleanup.sh` |
| `.../xdm/authdir/` | `/var/lib/xdm/authdir/` | `xdm-config`, `Xstartup` (it clears stale cookies), the Hatari tests' cookie lookup |
| `.../xdm/atwconf.pending` | `/var/lib/xdm/atwconf.pending` | `atwconf`, `Xsetup_0` |
| `/home/swapfile` | `/swapfile` (open question) | `swapfile.init`; the root slice has the room on the 2 GB image, and `/home` is for home directories |

## Add-on packages: `/opt`

| now | FHS | what has to change |
|---|---|---|
| `/usr/amx` (AMIX's libc and ld.so) | `/opt/amx` | `/opt/amx` has the same length as `/usr/amx`, so amixify's same-size patch of each program's interpreter path still works. Installed AMIX programs (apkg's, and bash) get patched again |
| `/usr/openwin` (XView, olwm, olvwm) | `/opt/openwin` | The FHS doesn't allow a large package straight under `/usr`. XView has the path compiled in, so this needs an XView rebuild plus OPENWINHOME in `Xsession`. Last, if ever |
| `/opt/amix` (apkg's packages) | stays | |
| `/etc/apkg.conf`, `/var/apkg/{cache,tmp}`, `/var/sadm/pkg` | stay | Upstream apkg chose these, and `/var/sadm` is SVR4's own |

## X11R6.3 itself

`/usr/x11r6` stays. It is FHS 2.3's X11R6 hierarchy, lowercased. FHS 3.0
moved X into `/usr`, but the stock X11R4 already occupies `/usr/bin/X11`
there. Renaming the tree would mean rebuilding X with a new ProjectRoot. A
`/usr/X11R6` link could give it the usual name.

## Order

1. **The umask fix**: done for build 23.
2. **The `/var` moves and new directories.** Only config files and a few C
   constants change (`atwconf`, `dhcpc`), with no package rebuilds.
3. **xdm's settings to `/etc/X11/xdm`.**
4. **Programs out of `/usr/local`**, with vim, nano and mtools rebuilt for
   `/usr`, and links left behind.
5. **`/usr/amx` to `/opt/amx`.**
6. **`/usr/openwin` to `/opt/openwin`**, if worth it.

**Checks for every stage:**
- the smoke tests pass
- after a boot and a login, nothing new has appeared in the old places
- no file anywhere has mode 666 or 777

**Upgrading a system already installed** (like the TT now) needs a script
that does the moves and leaves the links. Otherwise only a fresh card gets
the new layout.

## Open questions

- **Swap file:** move it to `/swapfile`, or keep `/home/swapfile`?
- **Old paths:** links for one release, or for good?
- **X:** add a `/usr/X11R6` link?
- **`xatwrun`:** with X in `/usr/x11r6/bin`, or in `/usr/bin`?
