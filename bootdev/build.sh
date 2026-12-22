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
# the acsi driver built into the kernel, for the root (driver-acsi/acsi.c -DACSI_STATIC)
sh "$here/../driver-acsi/mkstatic.sh" "$here/acsi.o" 2>&1 | grep -v 'within comment\|In file included\|^  *from \|built-in function .strcmp' || true
ls -l "$here/acsi.o"
# the ide driver built into the kernel too (driver-ide/ide.c -DIDE_STATIC)
sh "$here/../driver-ide/mkstatic.sh" "$here/ide.o" 2>&1 | grep -v 'within comment\|In file included\|^  *from \|built-in function .strcmp' || true
ls -l "$here/ide.o"
# ASVBOOT.PRG, which starts the loader from an IDE disk (TOS, the mint GCC)
m68k-atari-mint-gcc -O2 -m68030 -Wall -o "$here/ASVBOOT.PRG" "$here/asvboot.c"
m68k-atari-mint-strip "$here/ASVBOOT.PRG"
ls -l "$here/ASVBOOT.PRG"
# rootof, for rootdisk: a static ASV program
: "${ASV_SYSROOT:=$here/../xserver-r6/work/sysroot}"
ASV_SYSROOT=$ASV_SYSROOT "$here/../rsync/asv-static-cc" -O -o "$here/rootof" "$here/rootof.c"
ls -l "$here/rootof"
