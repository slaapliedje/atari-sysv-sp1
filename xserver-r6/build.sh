#!/bin/sh
# build.sh - cross-build X11R6.3 for Atari System V: the Xatw server, the
# client libraries (X11, Xt, Xaw, Xmu, Xext, ICE, SM, ...) and clients.
#
#   sh build.sh [WORKDIR]        (default: ./work)
#
# Needs gcc-cross-amix in ~/opt/asv-cross (or ASV_CROSS=<prefix>) with the
# ASV sysroot, plus git, curl, python3, a host gcc and cpp, and bdftopcf/mkfontdir. Fetches the
# X11R6.3 AMIX overlay at a pinned commit, whose install.sh downloads and
# checks the X.Org sources, then adds the ASV platform and the ATW800/2 ddx.
# Everything is linked statically against the X libraries; ASV's own
# libc, libsocket and libnsl are shared.
set -e
HERE=`cd "\`dirname "$0"\`" && pwd`
WORK=${1:-$HERE/work}
CROSS=${ASV_CROSS:-$HOME/opt/asv-cross}
AMIX_REPO=https://github.com/isoriano1968/x11r6.3-amix.git
AMIX_REV=cb61a2115659cb3ae27c649439edb2ca133131b6
REALROOT=$CROSS/m68k-cbm-sysv4/sysroot
CLIENTS="xdpyinfo xclock xlogo xterm twm xsetroot xset xlsfonts xfd xrdb xauth xdm xrefresh xwd"
# XFree86 3.3.6's xterm (ANSI colours) replaces R6.3's, which is kept as
# xterm-r63. The tarball is pinned: its SHA-256 was checked against the copy
# inside Debian's archived xfree86-1 3.3.6 source (snapshot.debian.org).
XF86_SRC=http://ftp.xfree86.org/pub/XFree86/3.3.6/source/X336src-1.tgz
XF86_SHA256=87231766bf967c0e6174e28c6bdf50e42c0f3f6c732489e455f4c405cfc43844

# the gcc-cross-amix wrapper must have the PIC fixes for GNU as (LC%N
# labels, long PLT calls) and AMIX_RETURN_D0_TO_A0
grep -q 'AMIX_RETURN_D0_TO_A0' "$CROSS/bin/m68k-cbm-sysv4-gcc" || {
	echo "the cross gcc wrapper lacks the PIC and return-register fixes; update gcc-cross-amix" >&2
	exit 1
}

mkdir -p "$WORK"
WORK=`cd "$WORK" && pwd`
SYSROOT=$WORK/sysroot
cd "$WORK"

# 1. a fixincluded shadow of the sysroot (see mksysroot.sh)
[ -d "$SYSROOT" ] || sh "$HERE/mksysroot.sh" "$REALROOT" "$SYSROOT"
CC="env AMIX_SYSROOT=$SYSROOT AMIX_RETURN_D0_TO_A0=1 $CROSS/bin/m68k-cbm-sysv4-gcc"

# 2. the sources: pinned AMIX overlay + X.Org archives + our changes
if [ ! -d x11r6.3-amix ]; then
	git clone -q "$AMIX_REPO" x11r6.3-amix
	(cd x11r6.3-amix && git checkout -q "$AMIX_REV")
fi
if [ ! -d xc ]; then
	sh x11r6.3-amix/install.sh "$WORK"
	chmod -R u+w xc
	(cd xc && patch -p1 < "$HERE/patches/x11r6.3-asv.patch")
	(cd xc && patch -p1 < "$HERE/patches/xnova-server.patch")
	(cd xc && patch -p1 < "$HERE/patches/xcd2-server.patch")
	(cd xc && patch -p1 < "$HERE/patches/font-speed.patch")
	sed "s|@ASV_CROSS@|$CROSS|g; s|@ASV_SYSROOT@|$SYSROOT|g" \
		"$HERE/config/asv.cf" > xc/config/cf/asv.cf
fi
# our servers' sources, on every run (cp -p only when changed, so make
# rebuilds what changed and nothing else)
mkdir -p xc/programs/Xserver/hw/atw xc/programs/Xserver/hw/nova xc/programs/Xserver/hw/cd2
for f in "$HERE"/hw/atw/* "$HERE/../xserver/atwKMap.c"; do	# (the keymap is the X11R4 server's too)
	cmp -s "$f" xc/programs/Xserver/hw/atw/`basename "$f"` || cp -p "$f" xc/programs/Xserver/hw/atw/
done
# Xnova (the Nova/Mach64) takes Xatw's keyboard and mouse code from there
for f in "$HERE"/hw/nova/*; do
	cmp -s "$f" xc/programs/Xserver/hw/nova/`basename "$f"` || cp -p "$f" xc/programs/Xserver/hw/nova/
done
# Xcd2 (the Crazy Dots II) too
for f in "$HERE"/hw/cd2/*; do
	cmp -s "$f" xc/programs/Xserver/hw/cd2/`basename "$f"` || cp -p "$f" xc/programs/Xserver/hw/cd2/
done
cd xc

# 3. objects every program links (asv.cf: AsvFpsetObjs):
#    - libcextra.o: what ASV's libc.so.1 leaves to the static libc.a (setitimer,
#      sys_errlist, cfree, crypt, the shadow and utmp calls, libm's fpset
#      helpers), with everything those need,
#      combined with ld -r
#    - asvcompat.o: BSD names over libc's _abi_* exports, syscall (ERESTART ->
#      EINTR), vfork, killpg
#    - asviob.o: stdio's stdin/stdout/stderr (see mksysroot.sh)
mkdir -p config/asv
if [ ! -f config/asv/asviob.o ]; then
	M=`PATH=$CROSS/bin:$PATH python3 "$HERE/libcextra.py" "$REALROOT/usr/lib/libc.a" \
		"$REALROOT/usr/lib/libc.so.1" _fpsetround _fpsetmask _fpsetsticky _fpgetround \
		setitimer getitimer sys_errlist sys_nerr cfree \
		crypt getspnam setspent endspent setutent getutid pututline endutent utmpname | grep -v -x -E 'syscall.o|vfork.o'`
	rm -rf config/asv/libc; mkdir -p config/asv/libc
	(cd config/asv/libc && "$CROSS/bin/m68k-cbm-sysv4-ar" x "$REALROOT/usr/lib/libc.a" $M &&
		"$CROSS/bin/m68k-cbm-sysv4-ld" -r -o ../libcextra.o *.o)
	cp "$HERE/config/asviob.c" config/asv/
	(cd config/asv && $CC -O -c asviob.c)
fi
# every run: atwCompat.c grows as programs need more BSD names
cp "$HERE/../xserver/atwCompat.c" config/asv/asvcompat.c
(cd config/asv && $CC -O -c asvcompat.c)

# 4. host tools: imake, and the two generators the build runs on the PC
if [ ! -x config/imake/imake ]; then
	gcc -O -w -std=gnu89 -Ulinux -U__linux__ -DASV_CROSS -Iinclude \
		-o config/imake/imake config/imake/imake.c
fi
./config/imake/imake -DASV -I./config/cf -DTOPDIR=. -DCURDIR=. -s xmakefile
make -f xmakefile Makefiles IMAKE_DEFINES=-DASV > Makefiles.log 2>&1
# (object and program both, or make relinks makestrs with the cross compiler)
gcc -O -w -std=gnu89 -Iinclude -c -o config/util/makestrs.o config/util/makestrs.c
gcc -o config/util/makestrs config/util/makestrs.o
touch config/util/makestrs
make -f xmakefile includes > includes.log 2>&1 || true
gcc -O -w -std=gnu89 -Iexports/include -o config/util/makekeys.host lib/X11/util/makekeys.c
./config/util/makekeys.host < exports/include/X11/keysymdef.h > lib/X11/ks_tables.h
make -f xmakefile includes > includes.log 2>&1

# 5. libraries, server, clients
for d in lib programs/Xserver; do
	(cd $d && make) > "$d/build.log" 2>&1 || { echo "build failed in $d, see xc/$d/build.log"; exit 1; }
done
for c in $CLIENTS; do
	(cd programs/$c && make $c) > "programs/$c/build.log" 2>&1 || { echo "build failed: $c"; exit 1; }
done
# resize: xterm's second program (on SVR4 it prints nothing; it sets the
# tty's window size with TIOCSWINSZ from xterm's cursor-position report)
(cd programs/xterm && make resize) > programs/xterm/resize.log 2>&1 || { echo "build failed: resize"; exit 1; }

# 5b. XFree86 3.3.6's xterm, in programs/xtermxf: xterm's own headers
#     included with quotes (xterm-quote-includes.py), then the ASV changes
#     (patches/xterm-xf86-asv.patch): no utmp, environ as _environ, the pty
#     modules pushed only when missing, setjmp for sigsetjmp, the colours
#     on without app-defaults, TERM=xterm-xfree86
if [ ! -d programs/xtermxf ]; then
	[ -f "$WORK/X336src-1.tgz" ] || curl -sfL "$XF86_SRC" -o "$WORK/X336src-1.tgz"
	echo "$XF86_SHA256  $WORK/X336src-1.tgz" | sha256sum -c --quiet || {
		echo "X336src-1.tgz: checksum mismatch" >&2; exit 1; }
	rm -rf "$WORK/xf86" && mkdir "$WORK/xf86"
	tar xzf "$WORK/X336src-1.tgz" -C "$WORK/xf86" xc/programs/xterm
	cp -r "$WORK/xf86/xc/programs/xterm" programs/xtermxf
	chmod -R u+w programs/xtermxf
	python3 "$HERE/xterm-quote-includes.py" programs/xtermxf > /dev/null
	(cd programs/xtermxf && patch -p1 < "$HERE/patches/xterm-xf86-asv.patch")
	(cd programs/xtermxf && ../../config/imake/imake -DASV -I../../config/cf \
		-DTOPDIR=../.. -DCURDIR=programs/xtermxf)
fi
(cd programs/xtermxf && make xterm) > programs/xtermxf/build.log 2>&1 || { echo "build failed: XFree86 xterm"; exit 1; }
python3 "$HERE/xterm-terminfo.py" programs/xtermxf/terminfo programs/xtermxf/xterm-xf86.ti

# 6. the wrapper hands ld absolute library paths and ASV's .so files have no
#    SONAME: rewrite the NEEDED entries to bare names (after the last link)
for p in Xserver/Xatw Xserver/Xnova Xserver/Xcd2 xterm/resize xtermxf/xterm `for c in $CLIENTS; do echo $c/$c; done`; do
	python3 "$HERE/../xserver/fixneeded.py" programs/$p > /dev/null
done

# xfuji: the Fuji on xdm's login screen
$CC -O -Iexports/include -c "$HERE/xdm/xfuji.c" -o programs/xfuji.o
$CC -o programs/xfuji programs/xfuji.o -Lexports/lib -lXext -lX11 \
	-lsocket -lsockhost -lnsl config/asv/libcextra.o config/asv/asvcompat.o \
	config/asv/asviob.o -rpath=/usr/x11r6/lib -rpath-link=exports/lib
python3 "$HERE/../xserver/fixneeded.py" programs/xfuji > /dev/null

# ttpanel: the front panel the session starts (xdm/Xsession)
$CC -O -Iexports/include -c "$HERE/xdm/ttpanel.c" -o programs/ttpanel.o
$CC -o programs/ttpanel programs/ttpanel.o -Lexports/lib -lX11 \
	-lsocket -lsockhost -lnsl config/asv/libcextra.o config/asv/asvcompat.o \
	config/asv/asviob.o -rpath=/usr/x11r6/lib -rpath-link=exports/lib
python3 "$HERE/../xserver/fixneeded.py" programs/ttpanel > /dev/null

# atwconf: the ATW800/2's screen mode in a dialog (the release takes it
# from $REL/atwconf: copy programs/atwconf there)
$CC -O -Iexports/include -c "$HERE/xdm/atwconf.c" -o programs/atwconf.o
$CC -o programs/atwconf programs/atwconf.o -Lexports/lib -lX11 \
	-lsocket -lsockhost -lnsl config/asv/libcextra.o config/asv/asvcompat.o \
	config/asv/asviob.o -rpath=/usr/x11r6/lib -rpath-link=exports/lib
python3 "$HERE/../xserver/fixneeded.py" programs/atwconf > /dev/null

# usbconf: USB in a window (devices, disks with Mount, joysticks live);
# the release takes it from $REL/usbconf
$CC -O -Iexports/include -I"$HERE/../driver-ub" -c "$HERE/xdm/usbconf.c" -o programs/usbconf.o
$CC -o programs/usbconf programs/usbconf.o -Lexports/lib -lX11 \
	-lsocket -lsockhost -lnsl config/asv/libcextra.o config/asv/asvcompat.o \
	config/asv/asviob.o -rpath=/usr/x11r6/lib -rpath-link=exports/lib
python3 "$HERE/../xserver/fixneeded.py" programs/usbconf > /dev/null

# xmatrix: the session's screen saver, falling green characters (the
# release takes it from $REL/xmatrix)
$CC -O -Iexports/include -c "$HERE/xdm/xmatrix.c" -o programs/xmatrix.o
$CC -o programs/xmatrix programs/xmatrix.o -Lexports/lib -lX11 \
	-lsocket -lsockhost -lnsl config/asv/libcextra.o config/asv/asvcompat.o \
	config/asv/asviob.o -rpath=/usr/x11r6/lib -rpath-link=exports/lib
python3 "$HERE/../xserver/fixneeded.py" programs/xmatrix > /dev/null

# ttlogout: log out, restart or shut down (the release takes it from
# $REL/ttlogout; xdm's Xreset does the last two)
$CC -O -Iexports/include -c "$HERE/xdm/ttlogout.c" -o programs/ttlogout.o
$CC -o programs/ttlogout programs/ttlogout.o -Lexports/lib -lX11 \
	-lsocket -lsockhost -lnsl config/asv/libcextra.o config/asv/asvcompat.o \
	config/asv/asviob.o -rpath=/usr/x11r6/lib -rpath-link=exports/lib
python3 "$HERE/../xserver/fixneeded.py" programs/ttlogout > /dev/null

# wmchooser: the window manager, picked on xdm's login screen (the release
# takes it from $REL/wmchooser; Xatw from $REL/Xatw)
$CC -O -Iexports/include -c "$HERE/xdm/wmchooser.c" -o programs/wmchooser.o
$CC -o programs/wmchooser programs/wmchooser.o -Lexports/lib -lX11 \
	-lsocket -lsockhost -lnsl config/asv/libcextra.o config/asv/asvcompat.o \
	config/asv/asviob.o -rpath=/usr/x11r6/lib -rpath-link=exports/lib
python3 "$HERE/../xserver/fixneeded.py" programs/wmchooser > /dev/null

# 7. an install tree: copy dist/usr/x11r6 to /usr/x11r6 on the machine
D=$WORK/dist/usr/x11r6
rm -rf "$WORK/dist"; mkdir -p $D/bin $D/lib
cp programs/Xserver/Xatw programs/Xserver/Xnova programs/Xserver/Xcd2 $D/bin/
for c in $CLIENTS; do cp programs/$c/$c $D/bin/; done
cp programs/xterm/resize $D/bin/
mv $D/bin/xterm $D/bin/xterm-r63
cp programs/xtermxf/xterm $D/bin/xterm
A=$D/lib/X11/app-defaults
mkdir -p $A
cp programs/xtermxf/XTerm.ad $A/XTerm
cp programs/xtermxf/XTerm-col.ad $A/XTerm-color
mkdir -p $D/lib/terminfo
cp programs/xtermxf/xterm-xf86.ti $D/lib/terminfo/
cp programs/ttpanel programs/atwconf programs/usbconf programs/xmatrix programs/ttlogout $D/bin/
mkdir -p $D/lib/X11/xdm $D/lib/X11/twm
cp programs/wmchooser $D/lib/X11/xdm/
cp "$HERE/xdm/system.twmrc" $D/lib/X11/twm/
for l in lib/*/lib*.so.[0-9]*; do cp $l $D/lib/; done

# xdm: the ASV configuration, xfuji, and the Fuji itself - taken from your
# own TOS ROM (TOS=path; a Hatari install's ROM if you have one), since the
# art is Atari's and does not ship with sp1. Without one there is no logo.
X=$D/lib/X11/xdm
mkdir -p $X
for f in xdm-config Xservers Xaccess Xresources Xsetup_0 Xstartup Xsession xrdb-nocpp; do
	cp "$HERE/xdm/$f" $X/
done
cp programs/xfuji $X/
if [ -z "$TOS" ]; then
	for t in /usr/share/hatari/tos306*.img /usr/share/hatari/tos206*.img \
		 /usr/share/hatari/tos404*.img; do
		[ -f "$t" ] && { TOS=$t; break; }
	done
fi
if [ -n "$TOS" ]; then
	python3 "$HERE/xdm/fuji-from-tos.py" "$TOS" $X/fuji.xbm
else
	echo "no TOS ROM given (TOS=...): the login screen will have no Fuji"
fi

# 8. fonts: the R6.3 BDF sources as PCF, compiled with the host's bdftopcf
#    and mkfontdir (PCF records its own byte and bit order). Uncompressed:
#    the server's gzip support would need zlib on the target.
for d in misc 75dpi 100dpi; do
	F=$D/lib/X11/fonts/$d
	mkdir -p $F
	for f in fonts/bdf/$d/*.bdf; do
		bdftopcf -t -o $F/`basename $f .bdf`.pcf $f
	done
	cp fonts/bdf/$d/fonts.alias $F/ 2>/dev/null || true
	mkfontdir $F
done
# ASV's tar cannot read GNU-format archives: pack V7, numeric owners. Two
# archives, each under the 16 MB a process may write by default (ULIMIT):
# the fonts, and everything else.
tar --format=v7 --owner=0 --group=0 -C $WORK/dist -cf $WORK/x11r6-asv.tar \
	--exclude=usr/x11r6/lib/X11/fonts usr
tar --format=v7 --owner=0 --group=0 -C $WORK/dist -cf $WORK/x11r6-fonts-asv.tar \
	usr/x11r6/lib/X11/fonts
ls -l $D/bin $D/lib $WORK/x11r6-asv.tar $WORK/x11r6-fonts-asv.tar
