# pcfs: the mount command, and the filesystem linked into the kernel
# (mkboot, INCLUDE:PCFS, buildsys); it is there from the next boot
for d in /usr/lib/fs/pcfs /etc/fs/pcfs
do	[ -d $d ] || mkdir -p $d || exit 1
	cp $FEAT/payload/mount $d/mount && chmod 555 $d/mount || exit 1
	chown bin $d/mount; chgrp bin $d/mount
done
cp $FEAT/payload/master.d-pcfs /etc/master.d/pcfs || exit 1
(cd $FEAT/payload && /usr/sbin/mkboot -m /etc/master.d -d /boot pcfs.o) || exit 1
grep "INCLUDE:PCFS" /stand/system > /dev/null || echo "INCLUDE:PCFS" >> /stand/system
/sbin/buildsys > /tmp/pcfs.buildsys 2>&1 || { tail -20 /tmp/pcfs.buildsys; exit 1; }
rm -f /tmp/pcfs.buildsys
[ -d /tos ] || mkdir /tos
ls -l /boot/PCFS /usr/lib/fs/pcfs/mount
touch $STATE/reboot
