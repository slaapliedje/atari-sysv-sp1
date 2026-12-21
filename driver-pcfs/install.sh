# install.sh - put pcfs (read-only FAT, see README.md) into the kernel and
# install its mount command. Run as root in a directory holding this
# script, pcfs.o, mount, fsck and master.d-pcfs (from build.sh):  sh install.sh
# Then reboot (init 6). Re-running is a no-op if pcfs.o is unchanged.
cd "`dirname $0`" || exit 1
for f in pcfs.o mount fsck master.d-pcfs; do
	[ -f $f ] || { echo "missing $f"; exit 1; }
done
for d in /usr/lib/fs/pcfs /etc/fs/pcfs; do
	[ -d $d ] || mkdir -p $d || exit 1
	for p in mount fsck; do cp $p $d/$p && chmod 555 $d/$p || exit 1; done
done
if cmp -s pcfs.o .built.o 2>/dev/null; then echo "kernel already carries this pcfs.o"; exit 0; fi
cp master.d-pcfs /etc/master.d/pcfs || exit 1
echo "== mkboot"
/usr/sbin/mkboot -m /etc/master.d -d /boot pcfs.o || { echo "MKBOOT FAILED"; exit 1; }
grep "INCLUDE:PCFS" /stand/system >/dev/null || echo "INCLUDE:PCFS" >> /stand/system
echo "== buildsys"
/sbin/buildsys || { echo "BUILDSYS FAILED"; exit 1; }
cp pcfs.o .built.o
echo "== kernel rebuilt with pcfs; reboot when ready, then: mount -F pcfs /dev/dsk/c1d0sf /tos"
