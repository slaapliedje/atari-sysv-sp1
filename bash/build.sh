#!/bin/sh
# build.sh - GNU bash 5.2.37 for Atari System V, cross-built on the PC as a
# static program (no shared libraries, no amx module needed on the TT).
#
#   sh build.sh          # -> work/bash (stripped), work/bash.1, work/bash.cat1
#
# Needs gcc-cross-amix at ~/opt/asv-cross (or ASV_CROSS=) with the ASV
# sysroot; the fixincluded shadow of it comes from ../rsync/work/sysroot
# (ASV_SYSROOT= names another), the compiler wrapper from ../rsync. On the
# PC: curl, bison, gcc.
#
# Built WITHOUT optimisation: gcc 2.7.2's optimiser miscompiles `long long'
# comparisons joined by && or || on the 68k, and the shell's arithmetic is
# 64-bit. The patch is the one the AMIX build uses (../amix/bash): the two
# systems' headers differ in nothing bash sees.
set -e
here=$(cd "$(dirname "$0")" && pwd)
: "${ASV_CROSS:=$HOME/opt/asv-cross}"
V=5.2.37
SHA256=9599b22ecd1d5787ad7d3b7bf0c59f312b3396d1e281175dd1f8a4014da621ff
work=${WORK:-$here/work}
mkdir -p "$work"
if [ -z "$ASV_SYSROOT" ]; then
	ASV_SYSROOT=$here/../rsync/work/sysroot
	[ -d "$ASV_SYSROOT" ] || sh "$here/../xserver-r6/mksysroot.sh" \
		"$ASV_CROSS/m68k-cbm-sysv4/sysroot" "$ASV_SYSROOT"
fi
ASV_SYSROOT=$(cd "$ASV_SYSROOT" && pwd)
export ASV_CROSS ASV_SYSROOT PATH="$ASV_CROSS/bin:$PATH"
cd "$work"

[ -f bash-$V.tar.gz ] || curl -sfLO https://ftp.gnu.org/gnu/bash/bash-$V.tar.gz
echo "$SHA256  bash-$V.tar.gz" | sha256sum -c --quiet
rm -rf bash-$V build
tar xzf bash-$V.tar.gz
(cd bash-$V && patch -p1 -s < "$here/bash-$V-asv.patch")

mkdir build && cd build
CC="$here/../rsync/asv-static-cc" AR=m68k-cbm-sysv4-ar RANLIB=m68k-cbm-sysv4-ranlib \
CC_FOR_BUILD=gcc CFLAGS="-O0 -D__amix" ac_cv_header_sys_file_h=no \
	../bash-$V/configure --host=m68k-unknown-sysv4 --build="$(gcc -dumpmachine)" \
	--prefix=/opt/bash --without-bash-malloc --disable-nls > configure.log 2>&1 ||
	{ tail -20 configure.log; exit 1; }
# the build-host tools (mksignames, mksyntax, ...) see the target's config.h
# expr.c alone is compiled with -O: gcc 2.7.2's cc1 aborts on it without
# (the shell's arithmetic is checked on the TT by tests/arith.sh)
hf="gcc -std=gnu89 -include $here/hostfix.h"
make -j"$(nproc)" CC_FOR_BUILD="$hf" > make.log 2>&1 ||
	{ make expr.o CFLAGS="-O -D__amix" CC_FOR_BUILD="$hf" >> make.log 2>&1 &&
	  make -j"$(nproc)" CC_FOR_BUILD="$hf" >> make.log 2>&1; } ||
	{ grep -E ':[0-9]+: |undefined|Error' make.log | grep -v warning | tail -20; exit 1; }
cp bash "$work/bash"
m68k-cbm-sysv4-strip "$work/bash"
cp ../bash-$V/doc/bash.1 "$work/bash.1"
# the manual, formatted here: the runtime images have no nroff
groff -man -Tascii -P-c -rLL=78n -rHY=0 "$work/bash.1" 2>/dev/null | col -bx > "$work/bash.cat1"
[ -s "$work/bash.cat1" ]
ls -l "$work/bash"
