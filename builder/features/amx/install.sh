# amx: the module, loaded at every boot (mod_load) and now; AMIX's
# libraries in /usr/amx
cp $FEAT/payload/amx /etc/conf/mod.d/amx && chmod 644 /etc/conf/mod.d/amx || exit 1
grep '^amx$' /etc/conf/mod_load > /dev/null || echo amx >> /etc/conf/mod_load
(cd /usr && tar xf $FEAT/payload/amx.tar) || exit 1
chown -R bin /usr/amx && chgrp -R bin /usr/amx && chmod 755 /usr/amx || exit 1
ls -l /usr/amx
/sbin/modadmin -l amx || exit 1
/sbin/modadmin -s
