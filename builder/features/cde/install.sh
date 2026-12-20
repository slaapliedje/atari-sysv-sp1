# cde: the packages through apkg's hook (which amixifies every program), then
# dtwm as a window manager xdm's chooser offers
PATH=/usr/apkg/bin:/opt/amix/bin:$PATH; export PATH
df /opt 2>/dev/null | tail -1
# apkg.allow lists what the packages need outside /opt/amix
apkg install cde < /dev/null || { echo "apkg install cde failed"; exit 1; }
for f in /usr/dt/bin/dtwm /usr/dt/bin/dtterm /opt/amix/X11R6/bin/xterm; do
	[ -f $f ] || { echo "cde: no $f"; exit 1; }
done
[ -d /usr/local/lib/sp1 ] || mkdir -p /usr/local/lib/sp1
# Xatw has no unix socket: AMIX clients go over TCP
cat > /usr/local/lib/sp1/dtwm <<'EOT'
#!/sbin/sh
# CDE's window manager for sp1's xdm session (asvbuild cde)
n=`echo "${DISPLAY:-:0}" | sed 's/.*:\([0-9]*\).*/\1/'`
DISPLAY=127.0.0.1:$n
PATH=/usr/dt/bin:/opt/amix/X11R6/bin:$PATH
export DISPLAY PATH
exec /usr/dt/bin/dtwm
EOT
chmod 755 /usr/local/lib/sp1/dtwm || exit 1
grep '^dtwm[ 	]' /etc/X11/wms > /dev/null || echo 'dtwm	/usr/local/lib/sp1/dtwm	CDE' >> /etc/X11/wms
cat /etc/X11/wms | grep -v '^#'
# the login records stay apart (amixify)
for f in /usr/dt/bin/dtterm /opt/amix/X11R6/bin/xterm; do
	if grep /var/adm/utmp $f > /dev/null; then echo "cde: $f still writes /var/adm/utmp"; exit 1; fi
done
df /opt 2>/dev/null | tail -1
exit 0
