# builder - the sp1 patcher

Builds an Atari System V disk image from a base image and the features
you pick, so a user assembles their own system instead of taking the
whole sp1 card: only the kernel memory fix, or that plus the DaynaPORT
driver, or everything.

    python3 asvbuild.py --list
    python3 asvbuild.py --base asv-vanilla-runtime.img --out mytt.img \
        --features kernel-ttram --set kernel-ttram.ttram_mb=256

The base image is left untouched; `--out` is a copy with the features
applied. The build log and the files each feature worked on are in
`--out`.work/.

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
- `ident`: /etc/asvbuild, the features and date of the build.
- `dlm`: the loadable-module loader linked into the kernel (one reboot).
- `dp`: the DaynaPORT SCSI/Link driver as a module, /dev/en0.
- `net`: host name, hosts, rc.inet, resolver, inetd; DHCP (sp1's dhcpc)
  or static.
- `tlk`: the ATW800/2's transputer links as a module.
- `ub`: USB on the Lightning VME or the NetUSBee as a module: sticks
  (/dev/dsk/usbN), keyboards and mice, ubtool and its daemon (one more
  reboot: the kernel gets ub's empty rows).
- `nu`: the NetUSBee's Ethernet as a module, /dev/nu0 (nuup.sh by hand).
- `x11`: sp1's X11R6.3 with Xatw, XView/OpenWindows, xdm and its
  window-manager chooser (olvwm by default), under /home/sp1.
- `amx`: runs AMIX 2.1 programs (the amx module, AMIX's libc in /usr/amx).
- `apkg`: the AMIX package client and engine from pkg.amigaux.org,
  limited to /opt/amix (on /home).
- `cde`: CDE 2.5 from pkg.amigaux.org, dtwm in xdm's chooser.
- `ssh`: Dropbear (~/dev/asv/dropbear) under inetd, Ed25519 host key.

A build with every feature takes about 15 minutes from the runtime image.
