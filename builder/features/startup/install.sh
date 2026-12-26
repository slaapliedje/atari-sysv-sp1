# startup: a quicker boot, by leaving out work the stock boot scripts do
# for nothing.  Options come in $FEAT/payload/options: ps (keep or
# rebuild), nfs (auto or always).  Each stock script changed is kept
# beside itself as NAME.pre-sp1; the rc?.d names are links to the same
# files, so cp (which writes into the file) changes them all.
. $FEAT/payload/options
echo "ps=$ps nfs=$nfs"
T=/tmp/startup.$$

# 1. /etc/init.d/sysetup deletes /etc/ps_data at every boot, and the next
# ps makes it again: 5.7 s of work on a TT, in the background, under the
# boot scripts that follow.  ps makes the file again by itself when /dev or
# /etc/passwd is newer than it, so the delete buys nothing.
F=/etc/init.d/sysetup
if [ -f $F ]; then
	if [ "$ps" = keep ]; then
		if grep '^/usr/bin/rm -f /etc/ps_data' $F > /dev/null; then
			[ -f $F.pre-sp1 ] || cp $F $F.pre-sp1
			sed 's|^/usr/bin/rm -f /etc/ps_data|# sp1 startup: &|' $F > $T &&
				grep '^# sp1 startup: /usr/bin/rm -f /etc/ps_data' $T > /dev/null &&
				cp $T $F || { echo "startup: $F not changed"; rm -f $T; exit 1; }
			echo "startup: $F keeps /etc/ps_data"
		elif grep '^# sp1 startup: /usr/bin/rm -f /etc/ps_data' $F > /dev/null; then
			echo "startup: $F keeps /etc/ps_data already"
		else
			echo "startup: $F is not the stock one: left as it is"
		fi
	elif grep '^# sp1 startup: /usr/bin/rm -f /etc/ps_data' $F > /dev/null; then
		sed 's|^# sp1 startup: \(/usr/bin/rm -f /etc/ps_data\)|\1|' $F > $T && cp $T $F || exit 1
		echo "startup: $F deletes /etc/ps_data at boot again"
	fi
fi

# 2. /etc/init.d/nfs (S22nfs in run levels 3 and 4) starts eleven NFS
# server and lock processes, shares and mounts: 8 s on a TT, and their
# memory, on a system that shares nothing and mounts nothing over NFS.
# auto: only when /etc/dfs/dfstab shares something or /etc/vfstab has an
# nfs line.  "sh /etc/init.d/nfs up" starts them by hand at any time.
F=/etc/init.d/nfs
if [ -f $F ]; then
	if grep '^# sp1 startup: begin' $F > /dev/null; then
		sed '/^# sp1 startup: begin/,/^# sp1 startup: end/d' $F > $T && cp $T $F || exit 1
	fi
	if [ "$nfs" = auto ]; then
		if grep '^set `who -r`' $F > /dev/null; then
			[ -f $F.pre-sp1 ] || cp $F $F.pre-sp1
			cat > $T.b <<'EOT'
# sp1 startup: begin (the patcher's startup feature, nfs=auto)
# nothing shared in /etc/dfs/dfstab and no nfs line in /etc/vfstab: the
# NFS processes are not started.  "sh /etc/init.d/nfs up" starts them.
if [ "$state" = start ]
then
	/usr/bin/grep '^[^#]' /etc/dfs/dfstab > /dev/null 2>&1 ||
	/usr/bin/grep '^[^#].*[ 	]nfs[ 	]' /etc/vfstab > /dev/null 2>&1 || exit
fi
# sp1 startup: end
EOT
			awk 'FILENAME == "'$T.b'" { b[++n] = $0; next }
			     { print; if (done == 0 && $0 ~ /^set .who -r./) { for (i = 1; i <= n; i++) print b[i]; done = 1 } }' $T.b $F > $T &&
				grep '^# sp1 startup: end' $T > /dev/null && cp $T $F ||
				{ echo "startup: $F not changed"; rm -f $T $T.b; exit 1; }
			echo "startup: $F starts NFS only when it is used"
		else
			echo "startup: $F is not the stock one: left as it is"
		fi
	else
		echo "startup: $F starts NFS at every boot"
	fi
fi
rm -f $T $T.b
exit 0
