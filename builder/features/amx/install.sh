# amx: the module, loaded at every boot (mod_load) and now; AMIX's
# libraries in /opt/sp1/amx.  /usr/amx and /var/amx are names amixify
# writes into every AMIX program in place of /usr/lib and /var/adm (the
# same length: a program's strings cannot grow), so they stay, as links
cp $FEAT/payload/amx /etc/conf/mod.d/amx && chmod 644 /etc/conf/mod.d/amx || exit 1
grep '^amx$' /etc/conf/mod_load > /dev/null || echo amx >> /etc/conf/mod_load
L=/opt/sp1/amx
if [ -d /usr/amx -a ! -h /usr/amx ]
then	# an older patcher's directory moves over
	[ -d $L ] || mkdir $L || exit 1
	(cd /usr/amx && find . -depth -print | cpio -pdm $L) || exit 1
	rm -rf /usr/amx
fi
[ -d $L ] || mkdir $L || exit 1
rm -f /usr/amx; ln -s $L /usr/amx || exit 1
(cd /opt/sp1 && tar xf $FEAT/payload/amx.tar) || exit 1
chown -R bin $L && chgrp -R bin $L && chmod 755 $L || exit 1
# AMIX's libnsl reads this in place of /etc/netconfig (amxtar.py): the
# same transports, with AMIX's own name-to-address modules
sed 's|/usr/lib/|/usr/amx/|g' /etc/netconfig > $L/netcf && chmod 644 $L/netcf || exit 1
for m in straddr.so tcpip.so resolv.so
do	[ -f $L/$m ] || { echo "amx: no $m in AMIX's core package"; exit 1; }
done
# AMIX programs' own login records (amixify points them here: AMIX's struct
# utmp is 36 bytes, ASV's 40)
V=/var/opt/sp1/amx
if [ -d /var/amx -a ! -h /var/amx ]
then	[ -d $V ] || mv /var/amx $V || exit 1
	rm -rf /var/amx
fi
[ -d $V ] || mkdir $V || exit 1
rm -f /var/amx; ln -s $V /var/amx || exit 1
for f in utmp utmpx wtmp wtmpx
do	[ -f $V/$f ] || cp /dev/null $V/$f || exit 1
done
chmod 755 $V; chmod 644 $V/*
ls -ld /usr/amx /var/amx; ls -l /usr/amx/
/sbin/modadmin -l amx || exit 1
/sbin/modadmin -s
