# nu: the module, its major registered at boot, /dev/nu0 (the clone
# device, 63, over nu's major 45), and nuup.sh for bringing nu0 up
cp $FEAT/payload/nu /etc/conf/mod.d/nu && chmod 644 /etc/conf/mod.d/nu || exit 1
grep '^sdev nu ' /etc/conf/mod_register > /dev/null || echo 'sdev nu 45' >> /etc/conf/mod_register
rm -f /dev/nu0
mknod /dev/nu0 c 63 45 && chmod 600 /dev/nu0 || exit 1
[ -d /usr/local/lib/netusbee ] || mkdir -p /usr/local/lib/netusbee || exit 1
cp $FEAT/payload/nuup.sh $FEAT/payload/strcf.nu /usr/local/lib/netusbee/ || exit 1
chmod 755 /usr/local/lib/netusbee/nuup.sh && chmod 644 /usr/local/lib/netusbee/strcf.nu || exit 1
# (registered at every boot by /etc/init.d/dlm from mod_register)
ls -l /dev/nu0 /etc/conf/mod.d/nu /usr/local/lib/netusbee
exit 0
