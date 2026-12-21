#!/bin/sh
# build.sh - pcfs on the PC: pcfs.o (the kernel part, ../kbuild.sh) and
# mount and fsck (static, ../rsync/asv-static-cc). Copy both with install.sh and
# master.d-pcfs to the TT and run install.sh there.
set -e
here=$(cd "$(dirname "$0")" && pwd)
sh "$here/../kbuild.sh" "$here/pcfs.c"
: "${ASV_SYSROOT:=$here/../rsync/work/sysroot}"
export ASV_SYSROOT
"$here/../rsync/asv-static-cc" -O -o "$here/mount" "$here/mount.c"
"$here/../rsync/asv-static-cc" -O -DASV -o "$here/fsck" "$here/fsck.c"
"${ASV_CROSS:-$HOME/opt/asv-cross}/bin/m68k-cbm-sysv4-strip" "$here/mount" "$here/fsck"
ls -l "$here/pcfs.o" "$here/mount" "$here/fsck"
