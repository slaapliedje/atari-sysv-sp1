#!/bin/sh
# build.sh [asv|host] - build xirc
#
#   asv   for Atari System V with gcc-cross-amix, linked against the
#         system's own shared libXm.so (OSF/Motif 1.1.1), libXt.so and
#         libX11.so; writes ./xirc. Needs:
#           ASV_XINC   ASV's X11R4 and Motif 1.1 headers: a directory with
#                      X11/ (an ASV system's /usr/include/X11) and Xm/ (its
#                      /home/X-distr/includeXm)   [~/opt/asv-motif/include]
#           ASV_XLIBS  libXm.so, libXt.so and libX11.so from an ASV
#                      system's /usr/lib, to link against (they are not
#                      copied into the program)   [~/opt/asv-motif/lib]
#           and ../xserver-r6/work (its shadow sysroot, and libcextra.o,
#           asvcompat.o and asviob.o for the shared libc: run
#           ../xserver-r6/build.sh once).
#   host  for this machine with its Motif (2.x): ./xirc-host, to try the
#         window out quickly.
set -e
here=$(cd "$(dirname "$0")" && pwd)
python3 "$here/mkscript.py"
case "${1:-asv}" in
host)
	${CC:-cc} -O -Wall -Wno-deprecated-declarations -o "$here/xirc-host" \
		"$here/xirc.c" -lXm -lXt -lX11
	ls -l "$here/xirc-host";;
asv)
	CROSS=${ASV_CROSS:-$HOME/opt/asv-cross}
	XR=$here/../xserver-r6/work
	INC=${ASV_XINC:-$HOME/opt/asv-motif/include}
	LIBS=${ASV_XLIBS:-$HOME/opt/asv-motif/lib}
	for f in "$INC/Xm/Xm.h" "$INC/X11/Intrinsic.h" "$LIBS/libXm.so" "$LIBS/libXt.so" \
	    "$LIBS/libX11.so" "$XR/sysroot" "$XR/xc/config/asv/asviob.o" \
	    "$XR/xc/config/asv/libcextra.o" "$XR/xc/config/asv/asvcompat.o"; do
		[ -e "$f" ] || { echo "build.sh: no $f (see the top of this file)" >&2; exit 1; }
	done
	CC="env AMIX_SYSROOT=$XR/sysroot AMIX_RETURN_D0_TO_A0=1 $CROSS/bin/m68k-cbm-sysv4-gcc"
	# ASV's cc defines SYSV and atari, which its X headers go by
	$CC -O -DSYSV -Datari -I"$here" -I"$INC" -c "$here/xirc.c" -o "$here/xirc.o"
	$CC -O -c "$here/asvstub.c" -o "$here/asvstub.o"
	$CC -o "$here/xirc" "$here/xirc.o" "$here/asvstub.o" -L"$LIBS" -lXm -lXt -lX11 \
		-lsocket -lnsl "$XR/xc/config/asv/libcextra.o" "$XR/xc/config/asv/asvcompat.o" \
		"$XR/xc/config/asv/asviob.o"
	python3 "$here/../xserver/fixneeded.py" "$here/xirc" > /dev/null
	"$CROSS/bin/m68k-cbm-sysv4-strip" "$here/xirc"
	rm -f "$here/xirc.o" "$here/asvstub.o"
	ls -l "$here/xirc";;
*)	echo "usage: build.sh [asv|host]" >&2; exit 2;;
esac
