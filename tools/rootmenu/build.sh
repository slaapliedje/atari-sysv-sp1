#!/bin/sh
# rootmenu.bin: the boot code for an Atari System V disk's root sector
# (bytes 0 to 0x1BF), from rootmenu.s with GNU as for m68k (the SVR4 one in
# the ASV cross toolchain).  The patcher's bootmenu feature puts it in.
set -e
cd "$(dirname "$0")"
AS=${AS:-$HOME/opt/asv-cross/bin/m68k-cbm-sysv4-as}
OBJCOPY=${OBJCOPY:-$HOME/opt/asv-cross/bin/m68k-cbm-sysv4-objcopy}
$AS -m68000 -o rootmenu.o rootmenu.s
$OBJCOPY -O binary rootmenu.o rootmenu.bin
rm -f rootmenu.o
n=$(wc -c < rootmenu.bin)
[ "$n" -le 448 ] || { echo "rootmenu.bin: $n bytes, more than the 448 a root sector has" >&2; exit 1; }
echo "rootmenu.bin: $n bytes (of 448)"
