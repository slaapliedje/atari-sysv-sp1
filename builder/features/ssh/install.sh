# ssh: Dropbear under inetd, an Ed25519 host key made here.  The programs
# in /opt/dropbear/bin with links in /opt/sp1/bin (on the PATH, a remote
# command's too: scp); the host key and the seed in /etc/opt/dropbear
. $FEAT/payload/options
D=/opt/dropbear; E=/etc/opt/dropbear
for d in $D $D/bin
do	[ -d $d ] || mkdir $d || exit 1
done
chmod 755 $D $D/bin
# an older patcher's place: its host key comes along (the machine keeps
# its identity), the programs go
if [ -d /etc/dropbear -a ! -d $E ]
then	mv /etc/dropbear $E || exit 1
fi
[ -d $E ] || mkdir $E || exit 1
chmod 700 $E
for p in dropbear dropbearkey dbclient scp
do	rm -f $D/bin/$p /usr/local/bin/$p
	cp $FEAT/payload/$p $D/bin/$p && chmod 755 $D/bin/$p || exit 1
	chown bin $D/bin/$p; chgrp bin $D/bin/$p
	rm -f /opt/sp1/bin/$p; ln -s $D/bin/$p /opt/sp1/bin/$p || exit 1
done
# the random pool's seed: written by every connection, so root's alone
cp $FEAT/payload/random-seed $E/random-seed && chmod 600 $E/random-seed || exit 1
k=$E/dropbear_ed25519_host_key
if [ ! -f $k ]
then	$D/bin/dropbearkey -t ed25519 -f $k || exit 1
fi
chmod 600 $k
# the service, and inetd's line for it
# (a re-install with another port moves the line; other ssh lines, udp, stay)
if grep "^ssh[ 	][ 	]*$port/tcp" /etc/inet/services > /dev/null
then	:
else	grep -v '^ssh[ 	][ 	]*[0-9][0-9]*/tcp' /etc/inet/services > /tmp/services.new
	echo "ssh		$port/tcp			# Secure Shell" >> /tmp/services.new
	cp /tmp/services.new /etc/inet/services || exit 1
fi
rm -f /tmp/services.new
grep -v '^ssh[ 	]' /etc/inet/inetd.conf > /tmp/inetd.new
echo "ssh	stream	tcp	nowait	root	$D/bin/dropbear	dropbear -i" >> /tmp/inetd.new
cp /tmp/inetd.new /etc/inet/inetd.conf && rm -f /tmp/inetd.new || exit 1
# a running inetd reads both files again (a live update: no restart needed)
p=`/usr/bin/ps -e | awk '$NF == "inetd" { print $1; exit }'`
[ -n "$p" ] && kill -1 $p
grep '^ssh' /etc/inet/services /etc/inet/inetd.conf
ls -l $D/bin $E
