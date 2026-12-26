# install.sh - build the ub driver (USB: the ISP1160 on the Lightning VME,
# the NetUSBee next) into the kernel, make /dev/ub0 and the disk devices,
# and install ubtool with its rc script (ub.init: `ubtool daemon` at
# boot, /etc/rc2.d/S75ub; /etc/default/ub names the bus).  UB_BIN=dir and
# UB_CONF=file choose other places for ubtool and the settings (the
# patcher: /opt/sp1/bin, /etc/opt/sp1/ub).  Run as root:
#   sh install.sh
# Then reboot, or `/etc/init.d/ub start` if only the daemon changed.  The
# object comes built on the PC (../kbuild.sh driver-ub/ub.c, GCC 2.7.2
# -O2) as ub.pc.o.  The kernel is rebuilt only if what goes into it
# changed; the rest is redone every time (cheap, and idempotent).
cd "`dirname $0`" || exit 1
[ -f ub.pc.o ] || { echo "no ub.pc.o: build it on the PC"; exit 1; }
[ -c /dev/ub0 ] || /sbin/mknod /dev/ub0 c 46 0
chmod 600 /dev/ub0
# the storage units: minor 16 + unit, block and raw
for n in 0 1 2 3; do
	[ -b /dev/dsk/usb$n ] || /sbin/mknod /dev/dsk/usb$n b 46 `expr 16 + $n`
	[ -c /dev/rdsk/usb$n ] || /sbin/mknod /dev/rdsk/usb$n c 46 `expr 16 + $n`
	chmod 600 /dev/dsk/usb$n /dev/rdsk/usb$n
done
# the joysticks: minor 32 + N, for everyone to read
for n in 0 1 2 3; do
	[ -c /dev/joy$n ] || /sbin/mknod /dev/joy$n c 46 `expr 32 + $n`
	chmod 444 /dev/joy$n
done
UB_BIN=${UB_BIN:-/usr/bin}; UB_CONF=${UB_CONF:-/etc/default/ub}
if [ -f ubtool ]; then
	rm -f $UB_BIN/ubtool
	cp ubtool $UB_BIN/ubtool && chmod 755 $UB_BIN/ubtool
fi
cp ub.init /etc/init.d/ub && chmod 744 /etc/init.d/ub
# the settings file is the machine's own once it exists
[ -f $UB_CONF ] || { cp ub.default $UB_CONF && chmod 644 $UB_CONF; }
rm -f /etc/rc2.d/S75ub /etc/rc0.d/K75ub
ln /etc/init.d/ub /etc/rc2.d/S75ub
ln /etc/init.d/ub /etc/rc0.d/K75ub
cat ub.c ub.h ub_io.c usb.c usb.h usb_defs.h usb_api.h hub.c hub.h ucd.c udd.c isp116x.c isp116x.h ubstor.c ubstor.h ubhid.c ubhid.h ubjoy.c ubjoy.h ubioc.h master.d-ub ub.pc.o > .src.c
# what the kernel was last built with is kept on the system: the payload
# folder is new at every build and live update
BUILT=/etc/conf/ub.built; [ -d /etc/conf ] || BUILT=.built.c
if cmp -s .src.c $BUILT 2>/dev/null && [ -f /boot/UB ] && grep "INCLUDE:UB" /stand/system > /dev/null; then echo "kernel already carries this ub; the daemon's rc script is in"; exit 0; fi
cp ub.pc.o ub.o
cp master.d-ub /etc/master.d/ub
echo "== mkboot"
/usr/sbin/mkboot -m /etc/master.d -d /boot ub.o || { echo "MKBOOT FAILED"; exit 1; }
grep "INCLUDE:UB" /stand/system >/dev/null || echo "INCLUDE:UB" >> /stand/system
echo "== buildsys"
/sbin/buildsys || { echo "BUILDSYS FAILED"; exit 1; }
cp .src.c $BUILT; rm -f .src.c
echo "== kernel rebuilt; reboot when ready"
