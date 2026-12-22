#!/bin/sh
# build.sh - ldacsi.bin, the boot loader's ACSI code (see ldacsi.c), for
# 0x1D7AB0; and its symbol addresses in ldacsi.map for patch-loader.py.
# The mint GCC compiles (to assembly), the SVR4 cross binutils assemble and
# link: the same pair as Manx's sysv4-cc, without its system headers.
set -e
here=$(cd "$(dirname "$0")" && pwd)
: "${ASV_CROSS:=$HOME/opt/asv-cross}"
: "${MINT_GCC:=m68k-atari-mint-gcc}"
B=$(mktemp -d)
trap 'rm -rf "$B"' EXIT
$MINT_GCC -Os -m68030 -fomit-frame-pointer -fno-builtin -ffreestanding -nostdinc \
	-fno-leading-underscore -fno-asynchronous-unwind-tables -fno-dwarf2-cfi-asm \
	-Wall -S -o "$B/ldacsi.s" "$here/ldacsi.c"
# (the SVR4 assembler takes the mint GCC's output as it is)
cp "$B/ldacsi.s" "$B/ldacsi.svr4.s"
"$ASV_CROSS/bin/m68k-cbm-sysv4-as" -m68030 -o "$B/ldacsi.o" "$B/ldacsi.svr4.s"
"$ASV_CROSS/bin/m68k-cbm-sysv4-ld" -N -Ttext 0x1D7AB0 -e ldentry -o "$B/ldacsi.elf" "$B/ldacsi.o"
"$ASV_CROSS/bin/m68k-cbm-sysv4-objcopy" -O binary --set-section-flags .bss=alloc,load,contents \
	"$B/ldacsi.elf" "$here/ldacsi.bin"
"$ASV_CROSS/bin/m68k-cbm-sysv4-nm" "$B/ldacsi.elf" | sort > "$here/ldacsi.map"
grep ' ldentry$' "$here/ldacsi.map"
ls -l "$here/ldacsi.bin"
