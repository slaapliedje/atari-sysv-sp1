#!/bin/sh
# mkstatic.sh - ide built into the kernel (it can hold the root: sp1
# bootdev/, the patcher's diskboot), on the PC:
#   sh driver-ide/mkstatic.sh OUT.o
# On ASV: cp master.d-ide /etc/master.d/ide; mkboot -m /etc/master.d
# -d /boot ide.o (OUT.o named ide.o); INCLUDE:IDE in /stand/system.
set -e
here=$(cd "$(dirname "$0")" && pwd)
: "${ASV_CROSS:=$HOME/opt/asv-cross}"
: "${ASV_SYSROOT:=$ASV_CROSS/m68k-cbm-sysv4/sysroot}"
dlm=$here/../dlm
"$ASV_CROSS/bin/m68k-cbm-sysv4-gcc" -O2 -D_KERNEL -DIDE_STATIC -nostdinc -I"$here" \
	-I"$dlm/asv/build/src/include" -I"$ASV_SYSROOT/usr/include" \
	-Wall -Wno-implicit -Wno-return-type -c "$here/ide.c" -o "$1"
