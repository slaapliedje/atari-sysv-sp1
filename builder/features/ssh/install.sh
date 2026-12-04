# ssh: Dropbear under inetd, an Ed25519 host key made here
. $FEAT/payload/options
[ -d /usr/local/bin ] || mkdir -p /usr/local/bin || exit 1
for p in dropbear dropbearkey dbclient scp
do	cp $FEAT/payload/$p /usr/local/bin/$p && chmod 755 /usr/local/bin/$p || exit 1
	chown bin /usr/local/bin/$p; chgrp bin /usr/local/bin/$p
done
[ -d /etc/dropbear ] || mkdir /etc/dropbear || exit 1
chmod 700 /etc/dropbear
# the random pool's seed: written by every connection, so root's alone
cp $FEAT/payload/random-seed /etc/dropbear/random-seed && chmod 600 /etc/dropbear/random-seed || exit 1
k=/etc/dropbear/dropbear_ed25519_host_key
if [ ! -f $k ]
then	/usr/local/bin/dropbearkey -t ed25519 -f $k || exit 1
fi
chmod 600 $k
# the service, and inetd's line for it
grep '^ssh[ 	]' /etc/inet/services > /dev/null ||
	echo "ssh		$port/tcp			# Secure Shell" >> /etc/inet/services
grep '^ssh[ 	]' /etc/inet/inetd.conf > /dev/null ||
	echo "ssh	stream	tcp	nowait	root	/usr/local/bin/dropbear	dropbear -i" >> /etc/inet/inetd.conf
grep '^ssh' /etc/inet/services /etc/inet/inetd.conf
ls -l /usr/local/bin/dropbear /etc/dropbear
