# pcfs: the mount command, and the filesystem linked into the kernel
# (mkboot, INCLUDE:PCFS, buildsys); it is there from the next boot
for d in /usr/lib/fs/pcfs /etc/fs/pcfs
do	[ -d $d ] || mkdir -p $d || exit 1
	for p in mount fsck; do
		cp $FEAT/payload/$p $d/$p && chmod 555 $d/$p || exit 1
		chown bin $d/$p; chgrp bin $d/$p
	done
done
cp $FEAT/payload/master.d-pcfs /etc/master.d/pcfs || exit 1
(cd $FEAT/payload && /usr/sbin/mkboot -m /etc/master.d -d /boot pcfs.o) || exit 1
grep "INCLUDE:PCFS" /stand/system > /dev/null || echo "INCLUDE:PCFS" >> /stand/system
/sbin/buildsys > /tmp/pcfs.buildsys 2>&1 || { tail -20 /tmp/pcfs.buildsys; exit 1; }
rm -f /tmp/pcfs.buildsys
[ -d /tos ] || mkdir /tos
ls -l /boot/PCFS /usr/lib/fs/pcfs/mount /usr/lib/fs/pcfs/fsck
touch $STATE/reboot
