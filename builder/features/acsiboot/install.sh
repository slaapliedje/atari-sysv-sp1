# acsiboot: driver-acsi built into the kernel in place of the drivers
# pack's empty acsi row (mkboot, buildsys), so it can hold the root;
# rootof and rootdisk, run first at boot. The loader was patched from
# the PC (host.py).
cd $FEAT/payload || exit 1
cp master.d-acsi /etc/master.d/acsi || exit 1
/usr/sbin/mkboot -m /etc/master.d -d /boot acsi.o || exit 1
grep '^INCLUDE:ACSI$' /stand/system > /dev/null || echo INCLUDE:ACSI >> /stand/system
# the module would find its rows taken: it is not tried at boot
if [ -f /etc/conf/mod_try ]
then	grep -v '^acsi$' /etc/conf/mod_try > /tmp/acsiboot.try && cp /tmp/acsiboot.try /etc/conf/mod_try
	rm -f /tmp/acsiboot.try
fi
for p in rootof rootdisk
do	cp $p /sbin/$p && chmod 555 /sbin/$p || exit 1
	chown root /sbin/$p; chgrp sys /sbin/$p
done
grep '^rd::sysinit:' /etc/inittab > /dev/null ||
{	awk '/^fs::sysinit:/ { print "rd::sysinit:/sbin/rootdisk </dev/console >/dev/console 2>&1" } { print }' /etc/inittab > /tmp/acsiboot.it &&
	grep '^rd::sysinit:' /tmp/acsiboot.it > /dev/null && cp /tmp/acsiboot.it /etc/inittab || exit 1
	rm -f /tmp/acsiboot.it
}
/sbin/buildsys > /tmp/acsiboot.buildsys 2>&1 || { tail -20 /tmp/acsiboot.buildsys; exit 1; }
rm -f /tmp/acsiboot.buildsys
ls -l /boot/ACSI /sbin/rootof /sbin/rootdisk
grep -n 'sysinit' /etc/inittab
touch $STATE/reboot
