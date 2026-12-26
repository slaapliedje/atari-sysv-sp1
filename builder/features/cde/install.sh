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
# CDE asks for its fonts by CDE's own names (-dt-interface system-...);
# its package carries the aliases that map them to X's 100dpi fonts, but
# without a fonts.dir beside them the X server refuses the directory
A=/opt/amix/dt/etc/cde/fontaliases
[ -f $A/fonts.alias ] || { echo "cde: no $A/fonts.alias"; exit 1; }
[ -f $A/fonts.dir ] || echo 0 > $A/fonts.dir || exit 1
cat > /opt/sp1/lib/dtwm <<'EOT'
#!/sbin/sh
# CDE for sp1's xdm session (asvbuild cde)
n=`echo "${DISPLAY:-:0}" | sed 's/.*:\([0-9]*\).*/\1/'`
DISPLAY=127.0.0.1:$n
PATH=/usr/dt/bin:/opt/amix/X11R6/bin:$PATH
NLSPATH=/opt/amix/dt/lib/nls/msg/C/%N.cat${NLSPATH:+:$NLSPATH}
export DISPLAY PATH NLSPATH
# CDE's font names (the server forgets them when the session ends)
/usr/x11r6/bin/xset +fp /opt/amix/dt/etc/cde/fontaliases/ 2>/dev/null
# CDE's database of file types and actions. Every CDE program needs it, and
# builds its own copy (two minutes of a TT's time each) unless it finds the
# shared one in /tmp, which only "dtdbcache -init" makes. Built here when
# there is none or a types file is newer, kept in ~/.dt for the next login,
# and linked to where the programs look.
c=/tmp/dtdbcache_$DISPLAY
k=$HOME/.dt/dbcache
p=`dtsearchpath 2>/dev/null | sed -n 's/^DTDATABASESEARCHPATH=\(.*\);$/\1/p'`
rm -f $c 2>/dev/null
if test -n "$p" && test -x /usr/dt/bin/dtdbcache; then
	dirs=`echo "$p" | sed "s/%L/${LANG:-C}/g" | tr ',' ' '`
	if test ! -s $k || test -n "`find $dirs -newer $k -print 2>/dev/null | sed 1q`"; then
		DTDATABASESEARCHPATH=$p LANG=${LANG:-C} dtdbcache -init 2>/dev/null
		if test -s $c && test ! -h $c; then
			mkdir -p $HOME/.dt
			cp $c $k.$$ && chmod 600 $k.$$ && mv $k.$$ $k
			rm -f $c $k.$$
		fi
	fi
	test -s $k && ln -s $k $c 2>/dev/null
fi
/usr/dt/bin/dtsession
r=$?
test -h $c && rm -f $c
test $r = 0 && exit 0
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
# the package's cde-rpc script (the ToolTalk database and calendar servers,
# both off by default) needs AMIX's own rc.subr, which is not here: it only
# said "not started" at every boot, as if CDE were broken
[ -f /usr/lib/amix/rc.subr ] || rm -f /etc/rc2.d/S78cde-rpc /etc/rc0.d/K38cde-rpc /etc/rc1.d/K38cde-rpc
exit 0
