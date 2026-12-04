# amx: the module, loaded at every boot (mod_load) and now; AMIX's
# libraries in /usr/amx
cp $FEAT/payload/amx /etc/conf/mod.d/amx && chmod 644 /etc/conf/mod.d/amx || exit 1
grep '^amx$' /etc/conf/mod_load > /dev/null || echo amx >> /etc/conf/mod_load
(cd /usr && tar xf $FEAT/payload/amx.tar) || exit 1
chown -R bin /usr/amx && chgrp -R bin /usr/amx && chmod 755 /usr/amx || exit 1
# AMIX programs' own login records (amixify points them here: AMIX's struct
# utmp is 36 bytes, ASV's 40)
[ -d /var/amx ] || mkdir /var/amx || exit 1
for f in utmp utmpx wtmp wtmpx
do	[ -f /var/amx/$f ] || cp /dev/null /var/amx/$f || exit 1
done
chmod 755 /var/amx; chmod 644 /var/amx/*
ls -l /usr/amx
/sbin/modadmin -l amx || exit 1
/sbin/modadmin -s
