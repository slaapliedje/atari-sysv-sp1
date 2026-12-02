# dp: the module where the loader looks, its major registered at boot,
# and /dev/en0 (the clone device, 63, over dp's major 41)
cp $FEAT/payload/dp /etc/conf/mod.d/dp && chmod 644 /etc/conf/mod.d/dp || exit 1
grep '^sdev dp ' /etc/conf/mod_register > /dev/null || echo 'sdev dp 41' >> /etc/conf/mod_register
rm -f /dev/en0
mknod /dev/en0 c 63 41 && chmod 644 /dev/en0 || exit 1
ls -l /dev/en0 /etc/conf/mod.d/dp; cat /etc/conf/mod_register
# this runs at the boot after dlm's relink: the loader is in, so load the
# module now as S02dlm will at every boot, and show it
/sbin/modadmin -r sdev dp 41 || exit 1
/sbin/modadmin -l dp || exit 1
/sbin/modadmin -s
