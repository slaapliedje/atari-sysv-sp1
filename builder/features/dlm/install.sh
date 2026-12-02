# dlm: the loader into /boot and /stand/system; the relink happens at the
# next boot (ckmunix sees /stand/system newer than the kernel)
cd $FEAT/payload || exit 1
chmod 755 mkksym modadmin
DLM_NOBUILD=1 sh ./install.sh || exit 1
cp dlm.init /etc/init.d/dlm && chmod 744 /etc/init.d/dlm || exit 1
rm -f /etc/rc2.d/S02dlm; ln /etc/init.d/dlm /etc/rc2.d/S02dlm || exit 1
[ -d /etc/conf/mod.d ] || mkdir -p /etc/conf/mod.d
[ -f /etc/conf/mod_register ] || { echo '# TYPE NAME MAJOR (sdev = STREAMS driver, cdev = character driver)' > /etc/conf/mod_register; }
[ -f /etc/conf/mod_load ] || { echo '# modules loaded at boot, one a line' > /etc/conf/mod_load; }
chmod 644 /etc/conf/mod_register /etc/conf/mod_load
grep INCLUDE:DLM /stand/system
touch $STATE/reboot
