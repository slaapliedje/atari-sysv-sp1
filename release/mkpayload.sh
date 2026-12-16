#!/bin/sh
# mkpayload.sh OUTDIR - gather everything the release build installs into
# OUTDIR/payload/ and tar it as OUTDIR/payload.tar (ustar, root-owned;
# ASV's tar reads it straight off a raw SCSI disk).  Run from a checkout
# of sp1 with the drivers' objects built (kbuild.sh), Manx built for sysv4
# (MANX), and the AMIX pieces built (see README.md): their locations are
# given by the variables below.
set -e
here=$(cd "$(dirname "$0")" && pwd); sp1=$(cd "$here/.." && pwd)
out=${1:?usage: mkpayload.sh OUTDIR}; mkdir -p "$out"
: "${MANX:=$HOME/dev/unix-browser}"
: "${REL:=$HOME/dev/asv-release}"            # amix/amx.tar, edt/, dl/
: "${STOCK:=$HOME/dev/asv/asv-richard/asv_boot.img}"
: "${GAMES:=$HOME/dev/asv-games}"            # dist/nethack-*.pkg (github.com/slaapliedje/asv-games)
p=$out/rel; rm -rf "$p"; mkdir -p "$p/sp1" "$p/files" "$p/edt" "$p/manx" "$p/stock"
need() { [ -e "$1" ] || { echo "missing: $1" >&2; exit 1; }; }
# the kernel drivers and dhcpc, sources + PC-built objects, without the
# per-machine tt/ scratch
for d in driver-dp driver-amix driver-snd driver-midi driver-nu driver-ub driver-tlk dhcpc; do
	mkdir -p "$p/sp1/$d"
	(cd "$sp1/$d" && find . -maxdepth 1 -type f ! -name '.built.c' ! -name '.src.c' ! -name '*.o' ! -name 'ubuser*' ! -name 'nuuser*' ! -name 'core' -print | cpio -pdm "$p/sp1/$d" 2>/dev/null)
done
for d in nu ub snd midi tlk; do need "$sp1/driver-$d/$d.o"; cp "$sp1/driver-$d/$d.o" "$p/sp1/driver-$d/$d.pc.o"; done
need "$sp1/driver-ub/ubtool"; cp "$sp1/driver-ub/ubtool" "$p/sp1/driver-ub/ubtool"
need "$sp1/dhcpc/dhcpc"; cp "$sp1/dhcpc/dhcpc" "$p/sp1/dhcpc/dhcpc"
# apkg's client side
mkdir -p "$p/sp1/amix"; cp "$sp1/amix/apkg-setup.sh" "$sp1/amix/amixify.c" "$sp1/amix/apkg-pkgadd" "$sp1/amix/apkg-pkgrm" "$p/sp1/amix/"
# the device tables and the stage scripts.  dp, nu and tlk are loadable
# modules (below), so the loader probes for none of them: no EDTP files,
# no rows, and the first boot never relinks the kernel for a card.  Two
# tables of the stock rows: .atw has the Riebl/Lance probe moved off the
# ATW800/2's video memory (the image's default, safe everywhere), .la the
# stock probe address (sp1hw installs it on a TT without the card, so a
# Riebl card is found)
egrep -v '^(DP|NU|TLK)[ 	]' "$REL/edt/edt_data.new" | sed 's/0xfec0fff0/0x00d0fff0/; s/0x0080fff0/0x00d0fff0/; s/0xfec10000/0x00d10000/; s/0x00810000/0x00d10000/' > "$p/edt/edt_data.atw"
egrep -v '^(DP|NU|TLK)[ 	]' "$REL/edt/edt_data.new" | sed 's/0x0080fff0/0xfec0fff0/; s/0x00d0fff0/0xfec0fff0/; s/0x00810000/0xfec10000/; s/0x00d10000/0xfec10000/' > "$p/edt/edt_data.la"
grep -q 0xfec0fff0 "$p/edt/edt_data.la" || { echo "edt_data.la: no LA row" >&2; exit 1; }
grep -q 0x00d0fff0 "$p/edt/edt_data.atw" || { echo "edt_data.atw: LA row not moved" >&2; exit 1; }
! egrep -q '^(DP|NU|TLK)[ 	]' "$p/edt/edt_data.atw" "$p/edt/edt_data.la" || { echo "edt_data: a module driver's row" >&2; exit 1; }
cp "$here/stage1.sh" "$here/stage2.sh" "$here/cleanup.sh" "$here/vtoc-2g.dat" "$here/manx-profile" "$p/"
# what the stock image had, to put back
python3 -I "$sp1/tools/ufs.py" "$STOCK" 102400 get /etc/rc2.d/S75rpc "$p/S75rpc.stock"
python3 -I "$sp1/tools/ufs.py" "$STOCK" 102400 get /etc/inet/hosts.net "$p/stock/hosts.net"
# the clock driver with the chip's year counted from 1968, as TOS counts
# it (tools/ttntp/README.md): the stock one reads a TT's clock two years
# ahead.  Small, so it rides with the probes in rel/edt (phase 1).
python3 -I "$sp1/tools/ufs.py" "$STOCK" 102400 get /boot/CLOCK "$p/stock/CLOCK"
python3 -I "$sp1/tools/ttntp/patch-clock.py" "$p/stock/CLOCK" "$p/edt/CLOCK.1968" >/dev/null
# the same for the mini kernel the loader boots to relink unix (it is
# never relinked itself, so its clock driver is the stock one: a relink
# on the real TT dated /stand/unix two years ahead)
python3 -I "$here/bfs.py" "$STOCK" 122880000 get mUNIX "$p/stock/mUNIX" >/dev/null
python3 -I "$sp1/tools/ttntp/patch-clock.py" "$p/stock/mUNIX" "$p/edt/mUNIX.clock" >/dev/null
# ... and with the page bookkeeping in TT-RAM (kernel/patch-ttram.py
# --linked): the stock mini kernel keeps the ~128 MB ceiling, and on a TT
# with 256 MB it panics at the first boot's relink before writing anything,
# so every boot relinks again (seen on the real TT, 2026-10-28)
python3 -I "$sp1/kernel/patch-ttram.py" --linked "$p/edt/mUNIX.clock" "$p/edt/mUNIX.1968" >/dev/null
rm -f "$p/edt/mUNIX.clock"
# the kernel objects with the page bookkeeping in TT-RAM and the probe
# up to 256 MB (kernel/patch-ttram.py): the image's kernel, since Atari
# System V does not boot without TT-RAM anyway; the stock ones stay in
# /stand as a fallback
python3 -I "$sp1/tools/ufs.py" "$STOCK" 102400 get /boot/KERNEL "$p/stock/KERNEL"
python3 -I "$sp1/tools/ufs.py" "$STOCK" 102400 get /boot/PLATFORM "$p/stock/PLATFORM"
python3 -I "$sp1/kernel/patch-ttram.py" "$p/stock/KERNEL" "$p/edt/KERNEL.256" "$p/stock/PLATFORM" "$p/edt/PLATFORM.256" 256 >/dev/null
# the stock kernel itself, for the new disk's /stand (the stock image's
# /stand has no room for a second kernel)
python3 -I "$here/bfs.py" "$STOCK" 122880000 get unix "$p/edt/unix.stock" >/dev/null
# the module loader (dlm/: Ash Nazag's DLM) and the drivers that load as
# modules: dp (DaynaPORT), nu (NetUSBee Ethernet), tlk (the ATW800/2's
# transputer links) and ub (USB) when their card answers, midi at the
# first open of /dev/midi, snd (DMA sound) and amx (AMIX binaries) at boot.  The modules
# are checked against the stock kernel's symbols: they may use nothing else.
ASV_KERNEL="$p/edt/unix.stock" sh "$sp1/dlm/asv/build.sh" >/dev/null
b=$sp1/dlm/asv/build
mkdir -p "$p/sp1/dlm/master.d" "$p/sp1/mod.d"
cp "$b/DLM.o" "$b/spare.o" "$b/mkksym" "$b/modadmin" "$b/install.sh" "$sp1/dlm/asv/dlm.init" "$p/sp1/dlm/"
cp "$b/master.d/"* "$p/sp1/dlm/master.d/"
for d in dp nu tlk snd midi amix ub; do sh "$sp1/driver-$d/mkmod.sh" "$b/exports" "$p/sp1/mod.d" >/dev/null 2>&1 || { echo "module $d" >&2; exit 1; }; done
printf 'sdev dp 41\nsdev nu 45\ncdev tlk 42\ncdev snd 43\ncdev midi 44\n' > "$p/sp1/mod.d/mod_register"
printf 'snd\namx\n' > "$p/sp1/mod.d/mod_load"
# what the first boot finds out, and the pieces it switches on
cp "$here/sp1hw" "$here/swapfile.init" "$here/rwhod.init" "$here/xdm.sh" "$p/files/"
cp "$sp1/xserver-r6/xdm/Xstartup" "$p/files/Xstartup"
cp "$sp1/xserver-r6/xdm/Xservers" "$p/files/Xservers"
cp "$sp1/xserver-r6/xdm/xdm-config" "$p/files/xdm-config"
cp "$sp1/xserver-r6/xdm/Xsetup_0" "$p/files/Xsetup_0"
for f in Xsession wms setwm.sh atwkbd.sh system.twmrc Mwm.colour mwm.sh mwmcolour.sh mwminstall.sh; do cp "$sp1/xserver-r6/xdm/$f" "$p/files/$f"; done
cp "$here/console.sh" "$p/files/console.sh"
need "$REL/Xatw"; cp "$REL/Xatw" "$p/files/Xatw"
# Xnova, for a Nova/Mach64 (release folders from 2026-12-10 on)
[ -f "$REL/Xnova" ] && cp "$REL/Xnova" "$p/files/Xnova"
need "$REL/wmchooser"; cp "$REL/wmchooser" "$p/files/wmchooser"
need "$REL/atwconf"; cp "$REL/atwconf" "$p/files/atwconf"
need "$REL/ttpanel"; cp "$REL/ttpanel" "$p/files/ttpanel"
need "$REL/jwm"; cp "$REL/jwm" "$p/files/jwm"; cp "$sp1/xserver-r6/jwm/system.jwmrc" "$p/files/system.jwmrc"
need "$REL/tprobe"; cp "$REL/tprobe" "$p/files/tprobe"
need "$REL/xtrees.cpio"; cp "$REL/xtrees.cpio" "$p/files/xtrees.cpio"
cp "$sp1/tools/ttntp/S99ttntp" "$p/files/S99ttntp"
cp "$sp1/tools/ttntp/usa.zic" "$p/files/usa.zic"
# the test and diagnostic programs, setboot, xatwrun
sh "$here/mktests.sh" "$p/files/tests" >/dev/null || exit 1
cp "$sp1/xserver-r6/xatwrun.sh" "$p/files/xatwrun"
# the userland
f=$p/files
need "$REL/amix/amx.tar"; cp "$REL/amix/amx.tar" "$f/amx.tar"
cp "$REL/dl/apkg/APKGENG-1.12.10.pkg" "$f/APKGENG.pkg"; cp "$REL/dl/apkg/APKG-0.3.15.pkg" "$f/APKG.pkg"
need "$sp1/amix/bash/work/bash"; cp "$sp1/amix/bash/work/bash" "$f/bash"
need "$sp1/amix/vim/work/vim-9.2.1189-amix.tar.gz"; cp "$sp1/amix/vim/work/vim-9.2.1189-amix.tar.gz" "$f/vim.tar.gz"
need "$sp1/amix/nano/work/nano-9.2-amix.tar"; cp "$sp1/amix/nano/work/nano-9.2-amix.tar" "$f/nano.tar"
need "$sp1/amix/mtools/work/mtools-4.0.49-asv.tar"; cp "$sp1/amix/mtools/work/mtools-4.0.49-asv.tar" "$f/mtools.tar"
need "$sp1/rsync/work/rsync"; cp "$sp1/rsync/work/rsync" "$f/rsync"
# NetHack, the one package of asv-games's dist/ the card installs
nh=$(ls "$GAMES"/dist/nethack-*.pkg 2>/dev/null) || true
[ "$(echo "$nh" | wc -w)" -eq 1 ] || { echo "want one nethack-*.pkg in $GAMES/dist, have: $nh" >&2; exit 1; }
cp "$nh" "$f/nethack.pkg"
need "$sp1/tools/ttntp/ttntp"; cp "$sp1/tools/ttntp/ttntp" "$f/ttntp"
need "$REL/dl/cacert/cacert.pem"; cp "$REL/dl/cacert/cacert.pem" "$f/cacert.pem"
for b in manx xmanx manxmail manxtrust ufetch t425wipe; do need "$MANX/build/sysv4/$b"; cp "$MANX/build/sysv4/$b" "$p/manx/"; done
cp "$MANX/tools/install.sh" "$p/manx/install.sh"
[ -f "$MANX/tools/S04t425wipe" ] && cp "$MANX/tools/S04t425wipe" "$p/manx/" || true
# names under 100 characters, as ustar wants; ASV extracts it into /, so
# the top directory is rel
(cd "$out" && find rel | awk 'length > 99 { print "long name: " $0; bad=1 } END { exit bad }')
(cd "$out" && rm -f payload.tar && tar --format=ustar --owner=root --group=root --mode=go-w -cf payload.tar rel && rm -rf rel)
ls -l "$out/payload.tar"
