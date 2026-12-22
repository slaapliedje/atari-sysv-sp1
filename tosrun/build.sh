#!/bin/sh
# build.sh [tests] - build tosrun
#
#   (no argument)  ./tosrun for Atari System V: a static program made with
#                  ../rsync/asv-static-cc (gcc-cross-amix's gcc 2.7.2).
#                  Needs ASV_SYSROOT, the shadow ASV sysroot (default
#                  ../xserver-r6/work/sysroot, made by ../xserver-r6/build.sh).
#   tests          also the TOS test programs in tests/, with the mint
#                  toolchain (m68k-atari-mint-gcc)
set -e
here=$(cd "$(dirname "$0")" && pwd)
: "${ASV_SYSROOT:=$here/../xserver-r6/work/sysroot}"
export ASV_SYSROOT
"$here/../rsync/asv-static-cc" -O -o "$here/tosrun" "$here/tosrun.c"
ls -l "$here/tosrun"
if [ "$1" = tests ]; then
	t=$here/tests
	# no C library: raw GEMDOS, BIOS and XBIOS calls
	m68k-atari-mint-gcc -m68000 -Os -nostdlib -nostartfiles -fno-builtin -o "$t/hello.tos" "$t/start.s" "$t/hello.c"
	m68k-atari-mint-gcc -m68000 -Os -nostdlib -nostartfiles -fno-builtin -o "$t/probe.tos" "$t/start.s" "$t/probe.c"
	# mintlib: stdio, floating point, time, directories, malloc
	m68k-atari-mint-gcc -m68020-60 -O2 -o "$t/libc.ttp" "$t/libc.c"
	ls -l "$t"/*.tos "$t"/*.ttp
fi
