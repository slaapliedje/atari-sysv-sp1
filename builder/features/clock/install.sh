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
# tzyear: this year's rule from the table into /etc/TIMEZONE. The rule names
# days of the year, so it changes every year; TZ=:Zone/Name would not, but
# libc then reads the zone file for every date, and ls -l takes six times as
# long. init drops the rule and passes on only the names and offsets, so what
# it starts itself (boot/xdm) has to read the file.
cat > $B/tzyear <<'EOT'
#!/sbin/sh
PATH=/usr/bin:/sbin:/usr/sbin
Y=/etc/opt/sp1/tzyears
[ -f $Y ] || exit 0
r=`awk '$1 == y { print $2 }' y=\`date '+19%y' | sed 's/^19\([0-6]\)/20\1/'\` $Y`
[ -n "$r" ] || exit 0
N=/etc/TIMEZONE.new
{
	echo "# made from $Y by /opt/sp1/bin/tzyear, at boot and every hour"
	# init hangs at boot on a quoted value with no ";" in it (a zone without
	# daylight saving, such as MST7:00:00); unquoted it starts.
	case "$r" in *\;*) echo "TZ='$r'" ;; *) echo "TZ=$r" ;; esac
	echo "export TZ"
} > $N || exit 1
cmp -s $N /etc/TIMEZONE || cp $N /etc/TIMEZONE
rm -f $N
exit 0
EOT
chmod 755 $B/tzyear || exit 1
cat > /etc/init.d/ttntp <<'EOT'
#!/sbin/sh
# rc2 runs every S script again at each change between run levels 2, 3
# and 4 (init 3, init 4).  From /etc/rc2.d this one acts only at boot
# (the state before, last in "who -r", is S or 1); by hand it always runs.
case "$0" in */rc2.d/*) case "`/sbin/who -r`" in *S|*1|*"S "|*"1 ") ;; *) exit 0 ;; esac ;; esac
# /etc/init.d/ttntp - the clock at boot (patcher feature clock, sp1
# tools/ttntp).  First the clock from the chip, which keeps local time
# with CHIP=tos and GMT otherwise (ttntp -b, -g), and the boot's utmp/wtmp
# records with it: before, it is the last shutdown's time or setclk's.  Then the network, first before rc2 ends and
# xdm starts; if it isn't up yet, every 15 seconds for ten minutes.
SERVER=; CHIP=tos
[ -f /etc/opt/sp1/clock ] && . /etc/opt/sp1/clock
[ -x /opt/sp1/bin/tzyear ] && /opt/sp1/bin/tzyear
[ -f /etc/TIMEZONE ] && . /etc/TIMEZONE; export TZ
T=/opt/sp1/bin/ttntp
Z=
case "$CHIP" in tos) Z=-z ;; esac
case "$1" in
start|'')
	if [ "$CHIP" = tos ]; then $T -q -b; else $T -q -g; fi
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
echo '23 * * * * /opt/sp1/bin/tzyear; . /etc/opt/sp1/clock; . /etc/TIMEZONE; [ -n "$SERVER" ] && /opt/sp1/bin/ttntp -q `[ "$CHIP" = tos ] && echo -z` $SERVER > /dev/null 2>&1' >> /tmp/clock.cron
cp /tmp/clock.cron $R && rm -f /tmp/clock.cron || exit 1
grep ttntp $R
# the time zone
# zone=keep brings no table: the one there stays, so next year's rule still comes
if [ -f $FEAT/payload/tzyears ]; then
	rm -f /etc/opt/sp1/tzyears
	cp $FEAT/payload/tzyears /etc/opt/sp1/tzyears && chmod 644 /etc/opt/sp1/tzyears && $B/tzyear || exit 1
	chmod 644 /etc/TIMEZONE
	ZONE=keep
elif [ -f $FEAT/payload/local.zic ]; then
	/usr/sbin/zic -d /usr/lib/locale/TZ $FEAT/payload/local.zic || { echo "clock: zic failed"; exit 1; }
	ZONE=":$ZONE"
fi
case "$ZONE" in
keep|'') ;;
*)	{ echo "TZ=$ZONE"; echo "export TZ"; } > /tmp/clock.tz && cp /tmp/clock.tz /etc/TIMEZONE || exit 1
	rm -f /tmp/clock.tz ;;
esac
cat /etc/TIMEZONE
. /etc/TIMEZONE; export TZ
date
[ -n "$SERVER" ] && $B/ttntp -n $SERVER
exit 0
