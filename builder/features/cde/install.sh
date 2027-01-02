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
# Those are 3168 aliases onto 19 character sets, and the X server takes 30
# seconds of a TT's time to read them at every login. dtfontalias writes
# the ones whose font family and character set this system has (a third,
# with X's own fonts) into a directory of its own; the session uses that.
cat > /opt/sp1/lib/dtfontalias <<'EOT'
#!/sbin/sh
# dtfontalias DIR: CDE's font aliases, without those no font here can match
# usage also: dtfontalias -stale DIR  (exit 0 when DIR must be made again)
A=/opt/amix/dt/etc/cde/fontaliases
F="/usr/x11r6/lib/X11/fonts /usr/lib/X11/fonts"
if test "$1" = -stale; then
	test -s $2/fonts.alias || exit 0
	# (the files by name: a walk through the font directories takes 7 s)
	test -n "`find $A/fonts.alias /usr/x11r6/lib/X11/fonts/*/fonts.dir /usr/lib/X11/fonts/*/fonts.dir -newer $2/fonts.alias -print 2>/dev/null | sed 1q`"
	exit
fi
d=$1
test -d $d || mkdir -p $d || exit 1
(for t in $F; do cat $t/*/fonts.dir; done 2>/dev/null |
	tr '[A-Z]' '[a-z]' | sed -n 's/^[^ ]* *//p' | cut -d- -f2,3,14,15 | sort -u | sed 's/^/K"/'
 # Latin-1 and CDE's symbols only (184 of the 1016 usable aliases: the server
 # takes 3 s over them, 10 s over all), unless a locale here could use the
 # Japanese, Korean, Chinese or Hebrew ones
 ls -d /usr/lib/locale/* /usr/dt/lib/nls/msg/* 2>/dev/null |
	egrep -i '/(ja|ko|zh|he|iw)[_.]|/(ja|ko|zh|he|iw)$|japan|korea|chin|taiwan|hebrew' > /dev/null && echo 'L"'
 tr '[A-Z]' '[a-z]' < $A/fonts.alias) | awk -F'"' '
$1 == "K" { have[$2] = 1; next }
$1 == "L" { wide = 1; next }
NF < 5 { print; next }
{ n = split($4, f, "-")
  if (n == 15 && have[f[2] "-" f[3] "-" f[14] "-" f[15]] != 1) next
  if (wide != 1) {
	m = split($2, g, "-")
	if (m == 15 && g[14] "-" g[15] != "iso8859-1" && g[14] != "dtsymbol") next
  }
  print }' |
 # CDE's own list gives the Latin-1 system font (menus, titles, labels) a
 # serif face, Lucida Bright, where every other character set has a sans
 # one: Lucida Sans in the same sizes (its widths differ, so any width)
 sed '/^"-dt-interface system-medium-r-normal-[a-z]* serif-.*-iso8859-1" /s/"-b&h-lucidabright-medium-r-normal--\([0-9]*-[0-9]*-[0-9]*-[0-9]*\)-p-[0-9]*-iso8859-1"/"-b\&h-lucida-medium-r-normal-sans-\1-p-*-iso8859-1"/' > $d/fonts.alias.$$ || exit 1
test -s $d/fonts.alias.$$ || { rm -f $d/fonts.alias.$$; exit 1; }
echo 0 > $d/fonts.dir
mv $d/fonts.alias.$$ $d/fonts.alias
EOT
chmod 755 /opt/sp1/lib/dtfontalias || exit 1
/opt/sp1/lib/dtfontalias /var/opt/sp1/cde/fontaliases || echo "cde: the short font alias list was not made; sessions make their own"
# the workspace menu with "Restart or shut down..." (x11's dialog) above
# CDE's own "Log out...": dtwm reads /etc/dt before /usr/dt
W=/usr/dt/config/C/sys.dtwmrc
if [ -f $W ]; then
	[ -d /etc/dt/config/C ] || mkdir -p /etc/dt/config/C
	sed '/^Menu DtRootMenu/,/^}/s|^\([ 	]*\)"Log out\.\.\."|\1"Restart or shut down..."         f.exec "/usr/x11r6/bin/ttlogout"\
&|' $W > /etc/dt/config/C/sys.dtwmrc && grep ttlogout /etc/dt/config/C/sys.dtwmrc > /dev/null &&
		chmod 644 /etc/dt/config/C/sys.dtwmrc || rm -f /etc/dt/config/C/sys.dtwmrc
fi
cat > /opt/sp1/lib/dtwm <<'EOT'
#!/sbin/sh
# CDE for sp1's xdm session (asvbuild cde)
n=`echo "${DISPLAY:-:0}" | sed 's/.*:\([0-9]*\).*/\1/'`
DISPLAY=127.0.0.1:$n
PATH=/usr/dt/bin:/opt/amix/X11R6/bin:$PATH
NLSPATH=/opt/amix/dt/lib/nls/msg/C/%N.cat${NLSPATH:+:$NLSPATH}
export DISPLAY PATH NLSPATH
# CDE's font names (the server forgets them when the session ends): the
# short list made at installation, or this user's own when fonts have
# been added or removed since, or all 3168 if neither can be had
fa=/var/opt/sp1/cde/fontaliases
if /opt/sp1/lib/dtfontalias -stale $fa; then
	fa=$HOME/.dt/fontaliases
	if /opt/sp1/lib/dtfontalias -stale $fa; then
		/opt/sp1/lib/dtfontalias $fa 2>/dev/null || fa=/opt/amix/dt/etc/cde/fontaliases
	fi
fi
/usr/x11r6/bin/xset +fp $fa/ 2>/dev/null
# CDE's database of file types and actions. Every CDE program needs it, and
# builds its own copy (two minutes of a TT's time each) unless it finds the
# shared one in /tmp, which only "dtdbcache -init" makes. Built here when
# there is none or a types file is newer, kept in ~/.dt for the next login,
# and linked to where the programs look. dtsearchpath, which says where the
# types are, takes 14 seconds itself: its answer is kept beside the cache and
# asked for again only when a types folder has come or gone.
c=/tmp/dtdbcache_$DISPLAY
k=$HOME/.dt/dbcache
rm -f $c 2>/dev/null
if test -x /usr/dt/bin/dtdbcache; then
	have=`ls -d $HOME/.dt/types /etc/dt/appconfig/types/* /usr/dt/appconfig/types/* 2>/dev/null`
	have=`echo ${LANG:-C} $have`
	dirs=
	if test -s $k && test -s $k.dirs && test "`sed -n 1p $k.dirs`" = "$have"; then
		dirs=`sed -n 2p $k.dirs`
	fi
	if test -z "$dirs" || test -n "`find $dirs -newer $k -print 2>/dev/null | sed 1q`"; then
		p=`dtsearchpath 2>/dev/null | sed -n 's/^DTDATABASESEARCHPATH=\(.*\);$/\1/p'`
		if test -n "$p"; then
			DTDATABASESEARCHPATH=$p LANG=${LANG:-C} dtdbcache -init 2>/dev/null
			if test -s $c && test ! -h $c; then
				mkdir -p $HOME/.dt
				cp $c $k.$$ && chmod 600 $k.$$ && mv $k.$$ $k
				rm -f $c $k.$$
				echo "$have" > $k.dirs
				echo "$p" | sed "s/%L/${LANG:-C}/g" | tr ',' ' ' >> $k.dirs
			fi
		fi
	fi
	test -s $k && ln -s $k $c 2>/dev/null
fi
# ttlogout (the Log out, Restart, Shut down dialog) ends a session with a
# TERM to this script; a shell waiting for a program in the foreground
# takes no notice until it ends, so dtsession runs behind a wait
q=
/usr/dt/bin/dtsession &
dp=$!
trap 'q=1; kill $dp 2>/dev/null' 15
wait $dp
r=$?
test -n "$q" && { wait $dp; r=0; }
test -h $c && rm -f $c
test $r = 0 && exit 0
exec /usr/dt/bin/dtwm
EOT
chmod 755 /opt/sp1/lib/dtwm || exit 1
grep '^dtwm[ 	]' /etc/X11/wms > /dev/null || echo 'dtwm	/opt/sp1/lib/dtwm	CDE' >> /etc/X11/wms
# the copy a live update compares /etc/X11/wms with gets the line too, or
# this line would count as the owner's edit at the next x11 update
W=/etc/opt/sp1/pristine/x11/%etc%X11%wms
if [ -f $W ]; then
	grep '^dtwm[ 	]' $W > /dev/null || echo 'dtwm	/opt/sp1/lib/dtwm	CDE' >> $W
fi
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
