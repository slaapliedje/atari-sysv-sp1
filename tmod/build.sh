#!/bin/sh
# build.sh [asv|host] - build tmod
#
#   asv   for Atari System V: ./tmod, a static program (no shared libc, no
#         amx module), made with ../rsync/asv-static-cc, gcc-cross-amix's
#         gcc 2.7.2. Needs ASV_SYSROOT, the shadow ASV sysroot (default
#         ../xserver-r6/work/sysroot, made by ../xserver-r6/build.sh).
#   host  for this machine: ./tmod-host, which writes WAV files only (-o),
#         to compare with other players.
set -e
here=$(cd "$(dirname "$0")" && pwd)
case "${1:-asv}" in
host)
	${CC:-cc} -std=c89 -O2 -Wall -Wextra -Wno-unused-parameter -o "$here/tmod-host" "$here/tmod.c"
	ls -l "$here/tmod-host";;
asv)
	: "${ASV_SYSROOT:=$here/../xserver-r6/work/sysroot}"
	export ASV_SYSROOT
	"$here/../rsync/asv-static-cc" -O2 -m68030 -DTMOD_ASV -o "$here/tmod" "$here/tmod.c"
	ls -l "$here/tmod";;
*)	echo "usage: build.sh [asv|host] (sp1/tmod)" >&2; exit 2;;
esac
