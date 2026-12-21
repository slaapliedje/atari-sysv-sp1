# clock: ttntp in /opt/sp1/bin, /etc/init.d/ttntp at boot (rc2.d/S99ttntp),
# an hourly cron line, and the time zone
. $FEAT/payload/settings
B=/opt/sp1/bin
rm -f $B/ttntp
cp $FEAT/payload/ttntp $B/ttntp && chmod 755 $B/ttntp || exit 1
C=/etc/opt/sp1/clock
cat > $C <<EOT
# the clock feature's settings, read by /etc/init.d/ttntp and cron
#  SERVER: the NTP time servers (none: no network time)
#  CHIP:   tos = the TT's clock chip on local time, as TOS keeps it; gmt = on GMT
SERVER="$SERVER"
CHIP=$CHIP
EOT
chmod 644 $C
cat > /etc/init.d/ttntp <<'EOT'
#!/sbin/sh
# rc2 runs every S script again at each change between run levels 2, 3
# and 4 (init 3, init 4).  From /etc/rc2.d this one acts only at boot
# (the state before, last in "who -r", is S or 1); by hand it always runs.
case "$0" in */rc2.d/*) case "`/sbin/who -r`" in *S|*1|*"S "|*"1 ") ;; *) exit 0 ;; esac ;; esac
# /etc/init.d/ttntp - the clock at boot (patcher feature clock, sp1
# tools/ttntp).  With CHIP=tos the kernel has read the chip's local time
# as GMT: ttntp -b moves the clock by the zone's offset, and the boot's
# utmp/wtmp records with it.  Then the network, first before rc2 ends and
# xdm starts; if it isn't up yet, every 15 seconds for ten minutes.
SERVER=; CHIP=tos
[ -f /etc/opt/sp1/clock ] && . /etc/opt/sp1/clock
[ -f /etc/TIMEZONE ] && . /etc/TIMEZONE
T=/opt/sp1/bin/ttntp
Z=
case "$CHIP" in tos) Z=-z ;; esac
case "$1" in
start|'')
	[ "$CHIP" = tos ] && $T -q -b
	[ -n "$SERVER" ] || exit 0
	if [ -s /etc/defaultrouter ]; then
		/usr/bin/netstat -rn | grep '^default' > /dev/null ||
			/usr/sbin/route add default `cat /etc/defaultrouter` 1 > /dev/null 2>&1
	fi
	if $T -q $Z $SERVER > /dev/null 2>&1; then
		:
	else
		(
			n=1
			while [ $n -lt 40 ]; do
				sleep 15
				$T -q $Z $SERVER > /dev/null 2>&1 && break
				n=`expr $n + 1`
			done
		) &
	fi
	;;
esac
exit 0
EOT
chmod 744 /etc/init.d/ttntp || exit 1
rm -f /etc/rc2.d/S99ttntp
ln /etc/init.d/ttntp /etc/rc2.d/S99ttntp || exit 1
# every hour, at 23 past: cron starts with a short environment, so the line
# reads the settings and the zone itself
R=/var/spool/cron/crontabs/root
grep -v 'ttntp' $R > /tmp/clock.cron
echo '23 * * * * . /etc/opt/sp1/clock; . /etc/TIMEZONE; [ -n "$SERVER" ] && /opt/sp1/bin/ttntp -q `[ "$CHIP" = tos ] && echo -z` $SERVER > /dev/null 2>&1' >> /tmp/clock.cron
cp /tmp/clock.cron $R && rm -f /tmp/clock.cron || exit 1
grep ttntp $R
# the time zone
if [ -f $FEAT/payload/local.zic ]; then
	# made by the patcher: this computer's zone (auto) or a named one
	/usr/sbin/zic -d /usr/lib/locale/TZ $FEAT/payload/local.zic || { echo "clock: zic failed"; exit 1; }
	sed "s|^TZ=.*|TZ=:$ZONE|" /etc/TIMEZONE > /tmp/clock.tz && cp /tmp/clock.tz /etc/TIMEZONE || exit 1
	rm -f /tmp/clock.tz
	ZONE=keep
fi
case "$ZONE" in
keep|'') ;;
US/*)
	L=/usr/lib/locale/TZ
	[ -f $L/US/Eastern.pre-2007 ] || for z in Eastern Central Mountain Pacific
	do	[ -f $L/US/$z ] && cp $L/US/$z $L/US/$z.pre-2007
	done
	/usr/sbin/zic -d $L $FEAT/payload/usa.zic || { echo "clock: zic failed"; exit 1; }
	sed "s|^TZ=.*|TZ=:$ZONE|" /etc/TIMEZONE > /tmp/clock.tz && cp /tmp/clock.tz /etc/TIMEZONE || exit 1
	rm -f /tmp/clock.tz ;;
*)
	sed "s|^TZ=.*|TZ=$ZONE|" /etc/TIMEZONE > /tmp/clock.tz && cp /tmp/clock.tz /etc/TIMEZONE || exit 1
	rm -f /tmp/clock.tz ;;
esac
grep '^TZ=' /etc/TIMEZONE
. /etc/TIMEZONE; export TZ
date
[ -n "$SERVER" ] && $B/ttntp -n $SERVER
exit 0
