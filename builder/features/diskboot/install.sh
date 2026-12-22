# diskboot: driver-acsi and driver-ide built into the kernel in place of
# the drivers pack's empty rows (mkboot, buildsys), so either can hold
# the root; rootof and rootdisk, run first at boot; ASVBOOT.PRG kept in
# /etc/opt/sp1/boot. The loader was patched from the PC (host.py).
cd $FEAT/payload || exit 1
for n in acsi ide
do	cp master.d-$n /etc/master.d/$n || exit 1
	/usr/sbin/mkboot -m /etc/master.d -d /boot $n.o || exit 1
done
grep '^INCLUDE:ACSI$' /stand/system > /dev/null || echo INCLUDE:ACSI >> /stand/system
grep '^INCLUDE:IDE$' /stand/system > /dev/null || echo INCLUDE:IDE >> /stand/system
# the modules would find their rows taken: they are not tried at boot
if [ -f /etc/conf/mod_try ]
then	egrep -v '^(acsi|ide)$' /etc/conf/mod_try > /tmp/diskboot.try && cp /tmp/diskboot.try /etc/conf/mod_try
	rm -f /tmp/diskboot.try
fi
for p in rootof rootdisk
do	cp $p /sbin/$p && chmod 555 /sbin/$p || exit 1
	chown root /sbin/$p; chgrp sys /sbin/$p
done
[ -d /etc/opt/sp1/boot ] || mkdir -p /etc/opt/sp1/boot
cp ASVBOOT.PRG /etc/opt/sp1/boot/ASVBOOT.PRG && chmod 644 /etc/opt/sp1/boot/ASVBOOT.PRG || exit 1
grep '^rd::sysinit:' /etc/inittab > /dev/null ||
{	awk '/^fs::sysinit:/ { print "rd::sysinit:/sbin/rootdisk </dev/console >/dev/console 2>&1" } { print }' /etc/inittab > /tmp/diskboot.it &&
	grep '^rd::sysinit:' /tmp/diskboot.it > /dev/null && cp /tmp/diskboot.it /etc/inittab || exit 1
	rm -f /tmp/diskboot.it
}
/sbin/buildsys > /tmp/diskboot.buildsys 2>&1 || { tail -20 /tmp/diskboot.buildsys; exit 1; }
rm -f /tmp/diskboot.buildsys
ls -l /boot/ACSI /boot/IDE /sbin/rootof /sbin/rootdisk /etc/opt/sp1/boot/ASVBOOT.PRG
grep -n 'sysinit' /etc/inittab
touch $STATE/reboot
