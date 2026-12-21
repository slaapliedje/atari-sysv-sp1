# net: the network configuration of a 1.1-06 (or UE12) system for en0.
# Options come in $FEAT/payload/options (NAME=VALUE lines).
. $FEAT/payload/options
echo "hostname=$hostname mode=$mode ip=$ip netmask=$netmask gateway=$gateway dns=$dns root_login=$root_login"
H=/etc/inet/hosts; [ -f /etc/inet/hosts.net ] && H=/etc/inet/hosts.net   # UE12 keeps the node's line there
# the node's name; the base image's own name (tenox's images: ultiasv at
# 10.0.2.15) goes from hosts with it
oldname=`cat /etc/nodename 2>/dev/null`
echo $hostname > /etc/nodename
for t in ticlts ticots ticotsord; do
	[ -d /etc/net/$t ] && echo "$hostname	$hostname" > /etc/net/$t/hosts
done
# the node's line: dhcpc rewrites it at boot in dhcp mode; static keeps it.
# The base image's own name and its "gateway" (Hatari's 10.0.2.2 on
# tenox's images) go: they belong to the network the image was made on.
cp $H /tmp/hosts.old
if [ -n "$oldname" -a "$oldname" != "$hostname" ]; then
	grep -v "[ 	]$oldname\$" /tmp/hosts.old > /tmp/hosts.new; mv /tmp/hosts.new /tmp/hosts.old
fi
grep -v "[ 	]gateway\$" /tmp/hosts.old > /tmp/hosts.new; mv /tmp/hosts.new /tmp/hosts.old
# a fixed address gets the node's line now; with DHCP, dhcpc writes it
# (and the router's "gateway" line) at each boot
if [ -n "$ip" ]; then
	grep -v "[ 	]$hostname\$" /tmp/hosts.old | grep -v "^$ip	" > /tmp/hosts.new
	echo "$ip	$hostname" >> /tmp/hosts.new
	[ -n "$gateway" ] && echo "$gateway	gateway" >> /tmp/hosts.new
else
	grep -v "[ 	]$hostname\$" /tmp/hosts.old > /tmp/hosts.new
fi
cp /tmp/hosts.new $H && chmod 644 $H
# rc.inet: the netmask on the ifconfig line; the default route in static mode
[ -f /etc/inet/rc.inet.pre-net ] || cp /etc/inet/rc.inet /etc/inet/rc.inet.pre-net
sed -e "s|^/usr/sbin/ifconfig en0 \`uname -n\`.*|/usr/sbin/ifconfig en0 \`uname -n\` netmask $netmask up -trailers|" \
    -e "/^\/usr\/sbin\/route add default/d" /etc/inet/rc.inet.pre-net > /tmp/rc.inet.new
if [ "$mode" = static -a -n "$gateway" ]; then
	# before rc.inet's final exit (appended after it, it never ran)
	if grep '^exit ' /tmp/rc.inet.new > /dev/null; then
		sed "/^exit /i\\
/usr/sbin/route add default $gateway 1" /tmp/rc.inet.new > /tmp/rc.inet.rt && mv /tmp/rc.inet.rt /tmp/rc.inet.new
	else
		echo "/usr/sbin/route add default $gateway 1" >> /tmp/rc.inet.new
	fi
fi
[ "$mode" = static -a -n "$dns" ] && echo "nameserver $dns" > /etc/resolv.conf
cp /tmp/rc.inet.new /etc/inet/rc.inet && chmod 744 /etc/inet/rc.inet
# inetd under the service access controller, as the stock set-up does it
grep '^inetd:' /etc/saf/_sactab > /dev/null || echo 'inetd:inetd::0:/usr/sbin/inetd	#internet daemon' >> /etc/saf/_sactab
[ -d /etc/saf/inetd ] || mkdir /etc/saf/inetd
[ -f /etc/saf/inetd/_pmtab ] || echo '# VERSION=1' > /etc/saf/inetd/_pmtab
chmod 755 /etc/saf/inetd; chmod 644 /etc/saf/inetd/_pmtab
# root over the network: login's CONSOLE line commented out
if [ "$root_login" = yes ]; then
	sed 's|^CONSOLE=|#CONSOLE=|' /etc/default/login > /tmp/login.new && cp /tmp/login.new /etc/default/login
else
	sed 's|^#CONSOLE=|CONSOLE=|' /etc/default/login > /tmp/login.new && cp /tmp/login.new /etc/default/login
fi
chmod 644 /etc/default/login
if [ "$mode" = dhcp ]; then
	DHCPC_BIN=/etc/opt/sp1/boot sh $FEAT/payload/dhcpc/install.sh /dev/en0 || exit 1
	rm -f /usr/local/bin/dhcpc
fi
rm -f /tmp/hosts.new /tmp/hosts.old /tmp/rc.inet.new /tmp/login.new
# netcard: at every boot, every card that answers (NetUSBee, DaynaPORT,
# Riebl) is brought up: strcf and rc.inet are made from these masters,
# the main card with the node's address, the others with DHCP leases of
# their own; with none the network runs on loopback only and the console
# says so
S=/etc/inet/strcf
[ -f /etc/inet/strcf.net ] || cp $S /etc/inet/strcf.net || exit 1
cp /etc/inet/rc.inet /etc/inet/rc.inet.net || exit 1
if [ "$mode" = dhcp ]; then touch /etc/inet/dhcpc.mode; else rm -f /etc/inet/dhcpc.mode; fi
[ -f /etc/inet/netcard.conf ] || echo auto > /etc/inet/netcard.conf
cp $FEAT/payload/netcard.init /etc/init.d/netcard && chmod 744 /etc/init.d/netcard || exit 1
# in.rwhod (rc.inet) stopped before K69inet, or it keeps /var busy at umountall
cp $FEAT/payload/rwhod.init /etc/init.d/rwhod && chmod 744 /etc/init.d/rwhod || exit 1
rm -f /etc/rc0.d/K68rwhod; ln /etc/init.d/rwhod /etc/rc0.d/K68rwhod || exit 1
rm -f /etc/rc2.d/S06netcard; ln /etc/init.d/netcard /etc/rc2.d/S06netcard || exit 1
chmod 644 /etc/inet/strcf.net /etc/inet/rc.inet.net /etc/inet/netcard.conf
# rc.inet has run already this boot: the features after this one get the
# network at the next boot
touch $STATE/reboot
echo "--- $H"; cat $H; echo "--- nodename: `cat /etc/nodename`"
# (the 1992 grep has no \| alternation: egrep)
egrep 'ifconfig en0|route add' /etc/inet/rc.inet
[ "$mode" = static -a -n "$gateway" ] && { tail -3 /etc/inet/rc.inet | grep 'route add default' > /dev/null || { echo "rc.inet: the default route is not before the exit"; exit 1; }; }
grep 'ifconfig en0 .*netmask' /etc/inet/rc.inet > /dev/null || { echo "rc.inet: the ifconfig line was not rewritten"; exit 1; }
exit 0
