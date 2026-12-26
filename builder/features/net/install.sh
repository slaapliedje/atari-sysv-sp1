# net: the network configuration of a 1.1-06 (or UE12) system.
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
# the node's own line goes too: netsetup writes it for a fixed address,
# dhcpc at each start with DHCP
grep -v "[ 	]$hostname\$" /tmp/hosts.old > /tmp/hosts.new
cp /tmp/hosts.new $H && chmod 644 $H
[ -f /etc/inet/rc.inet.pre-net ] || cp /etc/inet/rc.inet /etc/inet/rc.inet.pre-net
# netsetup changes the address later, on the running system; on the root
# filesystem with the rest the start needs, and with the other tools.
# dhcpc is there in both modes, so that netsetup can turn it on.
for d in /etc/opt/sp1/boot /opt/sp1/bin; do
	[ -d $d ] || mkdir -p $d || exit 1
	rm -f $d/netsetup; cp $FEAT/payload/netsetup $d/netsetup && chmod 755 $d/netsetup || exit 1
done
DHCPC_BIN=/etc/opt/sp1/boot sh $FEAT/payload/dhcpc/install.sh off > /dev/null || exit 1
rm -f /usr/local/bin/dhcpc
if [ "$mode" = static ]; then
	/etc/opt/sp1/boot/netsetup static "$ip" "$netmask" "$gateway" "$dns" || exit 1
else
	/etc/opt/sp1/boot/netsetup dhcp || exit 1
fi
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
rm -f /tmp/hosts.new /tmp/hosts.old /tmp/rc.inet.new /tmp/login.new
# netcard: at every boot, every card that answers (NetUSBee, DaynaPORT,
# Riebl) is brought up: strcf and rc.inet are made from these masters,
# the main card with the node's address, the others with DHCP leases of
# their own; with none the network runs on loopback only and the console
# says so
S=/etc/inet/strcf
[ -f /etc/inet/strcf.net ] || cp $S /etc/inet/strcf.net || exit 1
[ -f /etc/inet/rc.inet.net ] || exit 1
[ -f /etc/inet/netcard.conf ] || echo auto > /etc/inet/netcard.conf
cp $FEAT/payload/netcard.init /etc/init.d/netcard && chmod 744 /etc/init.d/netcard || exit 1
rm -f /etc/inet/netcard.sig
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
egrep 'ifconfig en0|route add' /etc/inet/rc.inet.net
[ "$mode" = static -a -n "$gateway" ] && { tail -3 /etc/inet/rc.inet.net | grep 'route add default' > /dev/null || { echo "rc.inet: the default route is not before the exit"; exit 1; }; }
grep 'ifconfig en0 .*netmask' /etc/inet/rc.inet.net > /dev/null || { echo "rc.inet: the ifconfig line was not rewritten"; exit 1; }
exit 0
