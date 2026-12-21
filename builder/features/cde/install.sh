# cde: the packages through apkg's hook (which amixifies every program), then
# dtwm as a window manager xdm's chooser offers
PATH=/usr/apkg/bin:/opt/amix/bin:$PATH; export PATH
df /opt 2>/dev/null | tail -1
# apkg.allow lists what the packages need outside /opt/amix
apkg install cde < /dev/null || { echo "apkg install cde failed"; exit 1; }
for f in /usr/dt/bin/dtwm /usr/dt/bin/dtterm /opt/amix/X11R6/bin/xterm; do
	[ -f $f ] || { echo "cde: no $f"; exit 1; }
done
# Xatw has no unix socket: AMIX clients go over TCP. dtsession is CDE's
# session manager: it starts dtwm, ToolTalk (ttsession) and the saved
# session's programs; if it fails to start, the session still gets dtwm
cat > /opt/sp1/lib/dtwm <<'EOT'
#!/sbin/sh
# CDE for sp1's xdm session (asvbuild cde)
n=`echo "${DISPLAY:-:0}" | sed 's/.*:\([0-9]*\).*/\1/'`
DISPLAY=127.0.0.1:$n
PATH=/usr/dt/bin:/opt/amix/X11R6/bin:$PATH
NLSPATH=/opt/amix/dt/lib/nls/msg/C/%N.cat${NLSPATH:+:$NLSPATH}
export DISPLAY PATH NLSPATH
/usr/dt/bin/dtsession && exit 0
exec /usr/dt/bin/dtwm
EOT
chmod 755 /opt/sp1/lib/dtwm || exit 1
grep '^dtwm[ 	]' /etc/X11/wms > /dev/null || echo 'dtwm	/opt/sp1/lib/dtwm	CDE' >> /etc/X11/wms
cat /etc/X11/wms | grep -v '^#'
# the login records stay apart (amixify)
for f in /usr/dt/bin/dtterm /opt/amix/X11R6/bin/xterm; do
	if grep /var/adm/utmp $f > /dev/null; then echo "cde: $f still writes /var/adm/utmp"; exit 1; fi
done
df /opt 2>/dev/null | tail -1
exit 0
