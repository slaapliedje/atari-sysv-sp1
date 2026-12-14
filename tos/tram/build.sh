#!/bin/sh
# Builds TMANDEL.PRG with the m68k-atari-mint cross compiler.
set -e
cd "$(dirname "$0")"
CC=${CC:-m68k-atari-mint-gcc}
python3 ../../tools/tram/tasm.py mandel.tas -c mandel_boot > mandel.h
$CC -O2 -m68000 -Wall -c tmandel.c tlink.c
$CC -O2 -m68030 -Wall -c fixed.c	# mulu.l 32x32->64 (a 68060 traps it to software)
$CC -c probe.s
$CC -o TMANDEL.PRG tmandel.o tlink.o fixed.o probe.o
m68k-atari-mint-strip TMANDEL.PRG 2>/dev/null || true
ls -l TMANDEL.PRG
