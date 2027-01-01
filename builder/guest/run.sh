# asvbuild's run.sh: runs inside ASV at run level 2 (from hook.sh), once
# per boot, until every feature in features.list is done.  Each feature's
# install.sh runs with REL, FEAT (its directory) and STATE set; it may
# touch $STATE/reboot to ask for a reboot (a kernel relink, settings read at
# boot). The reboot waits: a feature whose directory has "anyboot" (boot
# "any" in its feature.json) runs with one still pending, and the reboot
# comes before the first feature that needs the system as it boots. At the
# end a pending reboot is done only if the kernel still needs its relink.
#
# LIVE=1 (asvlive.py, on a running system): REL is where the payload was
# unpacked, the log is a file the patcher reads, a reboot a feature asks
# for is left to the patcher (LIVE REBOOT: run this again after it), and
# the end neither restores an rc script nor halts. cp, on the PATH ahead
# of the system's, replaces a program file instead of writing into it,
# so a running copy of it is not disturbed.
# init starts rc with umask 0: without this every file made here would be
# writable by any user
umask 022
if [ -n "$LIVE" ]; then
	[ -n "$REL" ] || { echo "LIVE without REL"; exit 1; }
	[ -d $REL/bin ] || mkdir $REL/bin
	cat > $REL/bin/cp <<'EOT'
#!/bin/sh
# asvlive's cp: a program is replaced by a new file, not written over, so
# a copy of it that is running keeps the old one (ASV's cp writes into
# a running program's file, and the program may crash when it next pages)
if [ $# -eq 2 ]; then
	d=$2
	[ -d "$d" ] && d=$d/`basename "$1"`
	# the new file starts as a copy of the old one, so that its mode and
	# owner stay (a script rewritten from a temporary file must stay a
	# program: shutdown came out as mode 644)
	if [ -f "$d" -a -x "$d" ]; then
		o=`ls -ld "$d" | awk '{ print $3, $4 }'`
		mv "$d" "$d.cp$$" && /usr/bin/cp -p "$d.cp$$" "$d" && {
			set -- $o "$@"; chown $1 "$d"; chgrp $2 "$d"; shift; shift; }
		rm -f "$d.cp$$"
	fi
fi
exec /usr/bin/cp "$@"
EOT
	chmod 755 $REL/bin/cp
	PATH=$REL/bin:$PATH; export PATH LIVE
else
	REL=/home/rel
fi
STATE=$REL/state; export REL STATE
# sp1's places, as the System V ABI has them for an add-on package:
# /opt/sp1 (bin: on the PATH, with a link to every other package's
# programs; lib), /etc/opt/sp1 (settings, what the boot found, and in
# boot/ what the boot needs with or without /opt mounted), /var/opt/sp1
for d in /opt /opt/sp1 /opt/sp1/bin /opt/sp1/lib /etc/opt /etc/opt/sp1 /etc/opt/sp1/boot /var/opt /var/opt/sp1
do	[ -d $d ] || { mkdir $d && chmod 755 $d; }
done
# "config": files the patcher writes and revises from version to version,
# that an owner may have changed too (the X session's scripts, the login
# profile below).  Treated as rpm treats a package's configuration files.
# $PRIS has each as the patcher last wrote it.  A file that still matches
# that copy is simply replaced.  One that was changed since stays, and
# the patcher's goes beside it as FILE.new.  With no copy to compare with
# (a system last updated by patcher 1.8.2 or older), or when the update
# was told to use the patcher's settings, the new one goes in and the one
# that was there is saved as FILE.old.  cfgsnap before the files are
# written, cfgsettle after; both take a name and the files.
# (touch, not ": > FILE", for an empty file: in a loop ASV's sh does that
# redirection at the first pass only)
PRIS=/etc/opt/sp1/pristine
flat() { echo "$1" | sed 's|/|%|g'; }
[ -d $STATE ] || mkdir $STATE
cfgsnap() {
	c=$STATE/cfg.$1; cn=$1; shift
	rm -rf $c; mkdir $c || return 0
	[ -n "$LIVE" ] || return 0
	for p in "$@"
	do	n=`flat $p`
		[ -f $p ] || continue
		if [ -f $PRIS/$cn/$n ]; then
			cmp -s $p $PRIS/$cn/$n && continue
			touch $c/$n.known
		fi
		/usr/bin/cp -p $p $c/$n
	done
}
cfgsettle() {
	c=$STATE/cfg.$1; cn=$1; shift
	[ -d $c ] || return 0
	[ -d $PRIS ] || { mkdir $PRIS && chmod 755 $PRIS; }
	[ -d $PRIS/$cn ] || { mkdir $PRIS/$cn && chmod 755 $PRIS/$cn; }
	for p in "$@"
	do	n=`flat $p`
		[ -f $p ] || continue
		same=
		[ -f $PRIS/$cn/$n ] && cmp -s $p $PRIS/$cn/$n && same=1
		/usr/bin/cp -p $p $PRIS/$cn/$n
		[ -f $c/$n ] || continue
		cmp -s $p $c/$n && continue
		if [ -n "$same" -a "$SETTINGS" != defaults ]; then
			# the patcher's is what it was: only the owner's differs
			/usr/bin/cp -p $c/$n $p
		elif [ -f $c/$n.known -a "$SETTINGS" != defaults ]; then
			/usr/bin/cp -p $p $p.new && /usr/bin/cp -p $c/$n $p
			echo "== $cn: $p was changed on this system and is kept; the patcher's is $p.new"
		else
			/usr/bin/cp -p $c/$n $p.old
			echo "== $cn: $p is the patcher's now; the one that was there is $p.old"
		fi
	done
	rm -rf $c
}
cfgsnap base /etc/opt/sp1/profile
# what a login and an X session add to their environment
cat > /etc/opt/sp1/profile <<'EOT'
# /etc/opt/sp1/profile - sp1's additions to a login's environment: read
# by /etc/profile and by the X session (asvbuild writes it)
case ":$PATH:" in
*:/opt/sp1/bin:*)	;;
*)	PATH=$PATH:/opt/sp1/bin; export PATH ;;
esac
if [ -f /opt/manx/share/cacert.pem ]; then
	MANX_CAFILE=/opt/manx/share/cacert.pem; export MANX_CAFILE
fi
# the manual pages of sp1's commands: man asvcheck, man sp1 for the list
case ":$MANPATH:" in
*:/opt/sp1/man:*)	;;
*)	MANPATH=${MANPATH:-/usr/share/man:/usr/local/man}:/opt/sp1/man; export MANPATH ;;
esac
EOT
chmod 644 /etc/opt/sp1/profile
cfgsettle base /etc/opt/sp1/profile
grep '/etc/opt/sp1/profile' /etc/profile > /dev/null ||
	echo '[ -r /etc/opt/sp1/profile ] && . /etc/opt/sp1/profile' >> /etc/profile
# a .profile that sets PATH outright (root's on some stock images, and
# the one new accounts are given) undoes that: there the line goes last
for p in /.profile /root/.profile /etc/skel/.profile
do	[ -f $p ] || continue
	grep '^PATH=/' $p > /dev/null || continue
	grep '/etc/opt/sp1/profile' $p > /dev/null ||
		echo '[ -r /etc/opt/sp1/profile ] && . /etc/opt/sp1/profile' >> $p
done
# a step's start and end: into the log (stdout), onto the console so
# Hatari's window is not silent for minutes, and the log so far to the PC
# now and not only at the next reboot, so the patcher can show progress
say() {
	echo "$*"
	echo "asvbuild: $*" > /dev/console
	[ -n "$LIVE" ] && return
	cat $REL/log > /dev/dsk/c3d0sf
	sync
}
# and every half minute while a step runs, so what the step itself prints
# (a download's progress, an error it is waiting on) reaches the PC too
if [ -z "$LIVE" ]; then
	( while :; do sleep 30; cat $REL/log > /dev/dsk/c3d0sf; done ) &
	FLUSH=$!
else
	FLUSH=
fi
# asvsettings, and what it works on.  On a running system a feature that
# was installed before comes with "settings": the files its install.sh
# writes that an owner changes afterwards (by hand, or with netsetup,
# atwconf, setwm).  They are copied before install.sh runs; the ones that
# differ afterwards are kept as the owner had them, with the patcher's
# beside them (SETTINGS=defaults: the other way round), as dpkg does with
# a package's configuration files.
SETD=/etc/opt/sp1/settings
if [ -f $REL/asvsettings ]; then
	rm -f /opt/sp1/bin/asvsettings
	/usr/bin/cp $REL/asvsettings /opt/sp1/bin/asvsettings && chmod 755 /opt/sp1/bin/asvsettings
fi
# the manual: /opt/sp1/man, sources first and the formatted pages after
# them, so that man takes those as up to date and does not run nroff
if [ -d $REL/man ]; then
	for s in man1 man4 cat1 cat4
	do	[ -d $REL/man/$s ] || continue
		[ -d /opt/sp1/man/$s ] || mkdir -p /opt/sp1/man/$s
		/usr/bin/cp $REL/man/$s/* /opt/sp1/man/$s/
		chmod 755 /opt/sp1/man /opt/sp1/man/$s; chmod 644 /opt/sp1/man/$s/*
	done
	# a system with no man of its own (the runtime images): a small one
	# that shows the formatted pages
	if [ ! -f /usr/ucb/man -a ! -f /usr/bin/man ]; then
		cat > /opt/sp1/bin/man <<'EOT'
#!/sbin/sh
# man - shows sp1's manual pages (this system has no man of its own)
[ $# -ge 1 ] || { echo "usage: man NAME (man sp1 lists sp1's commands)"; exit 2; }
for n in "$@"
do	f=
	for s in 1 4
	do	[ -f /opt/sp1/man/cat$s/$n.$s ] && { f=/opt/sp1/man/cat$s/$n.$s; break; }
	done
	[ -n "$f" ] || { echo "man: no page for $n in /opt/sp1/man"; continue; }
	if [ -t 1 ]; then pg $f; else cat $f; fi
done
EOT
		chmod 755 /opt/sp1/bin/man
	fi
fi
snap() {
	[ -n "$LIVE" -a -f $FEAT/settings ] || return 0
	rm -rf $SETD/$f
	mkdir -p $SETD/$f || return 0
	for p in `cat $FEAT/settings`
	do	n=`flat $p`
		if [ -f $p ]; then /usr/bin/cp $p $SETD/$f/$n.yours; else touch $SETD/$f/$n.yours.absent; fi
	done
}
settle() {
	[ -n "$LIVE" -a -f $FEAT/settings -a -d $SETD/$f ] || return 0
	changed=
	for p in `cat $FEAT/settings`
	do	n=`flat $p`
		if [ -f $p ]; then
			if [ -f $SETD/$f/$n.yours ] && cmp -s $p $SETD/$f/$n.yours; then
				rm -f $SETD/$f/$n.yours; continue
			fi
			/usr/bin/cp $p $SETD/$f/$n.new
		else
			if [ -f $SETD/$f/$n.yours.absent ]; then
				rm -f $SETD/$f/$n.yours.absent; continue
			fi
			touch $SETD/$f/$n.new.absent
		fi
		echo $p >> $SETD/$f/list
		changed="$changed $p"
	done
	if [ -z "$changed" ]; then
		rm -rf $SETD/$f
		return 0
	fi
	chmod -R go-rwx $SETD/$f
	echo "== $f: settings on this system differ from the patcher's:$changed"
	/opt/sp1/bin/asvsettings diff $f
	if [ "$SETTINGS" = defaults ]; then
		echo new > $SETD/$f/now
		echo "== $f: the patcher's settings are in (asvsettings keep $f puts yours back)"
	else
		/opt/sp1/bin/asvsettings keep $f > /dev/null
		echo "== $f: your settings are kept (asvsettings defaults $f puts the patcher's in)"
	fi
}
echo "== asvbuild boot `cat $STATE/boots 2>/dev/null || echo 0` `date`"
expr `cat $STATE/boots 2>/dev/null || echo 0` + 1 > $STATE/boots
for f in `cat $REL/features.list`; do
	[ -f $STATE/$f.done ] && continue
	FEAT=$REL/features/$f; export FEAT
	if [ -f $STATE/reboot -a ! -f $FEAT/anyboot ]; then
		rm -f $STATE/reboot
		if [ -n "$LIVE" ]; then
			echo "== reboot needed before $f"
			sync
			echo "LIVE REBOOT"
			exit 0
		fi
		echo "== reboot before $f"
		kill $FLUSH
		cat $REL/log > /dev/dsk/c3d0sf
		sync; sync
		/sbin/init 6
		exit 0
	fi
	if [ -f $FEAT/install.sh ]; then
		say "== feature $f"
		snap
		cf=; [ -f $FEAT/config ] && cf=`cat $FEAT/config`
		[ -n "$cf" ] && cfgsnap $f $cf
		if sh $FEAT/install.sh; then
			settle
			[ -n "$cf" ] && cfgsettle $f $cf
			# the options it was installed with, for a later update
			if [ -f $FEAT/options.used ]; then
				[ -d /etc/opt/sp1/options ] || mkdir /etc/opt/sp1/options
				/usr/bin/cp $FEAT/options.used /etc/opt/sp1/options/$f && chmod 644 /etc/opt/sp1/options/$f
			fi
			say "== feature $f done"
		else
			# what was the owner's stays the owner's after a failure too
			SETTINGS= settle
			[ -n "$cf" ] && SETTINGS= cfgsettle $f $cf
			echo "== feature $f FAILED"
			[ -n "$FLUSH" ] && kill $FLUSH
			echo "BUILD FAILED $f"
			exit 1
		fi
	fi
	touch $STATE/$f.done
done
# a relink still pending (/stand/system newer than the kernel): it is done
# here, at one more boot, and not on the user's first
# a feature that changed something only a boot puts to work, but that
# need not hold up the features after it, touches $STATE/reboot-end
LIVEBOOT=
[ -f $STATE/reboot-end ] && LIVEBOOT=1
if [ -f $STATE/reboot -a -n "$LIVE" ]; then
	rm -f $STATE/reboot
	LIVEBOOT=1	# said at the end: the update is in, a reboot puts it to work
elif [ -f $STATE/reboot ]; then
	rm -f $STATE/reboot
	if [ -n "`find /stand/system -newer /stand/unix -print`" ]; then
		echo "== reboot for the kernel's relink"
		kill $FLUSH
		cat $REL/log > /dev/dsk/c3d0sf
		sync; sync
		/sbin/init 6
		exit 0
	fi
fi
# a feature's final.sh: what can only be done once every feature has put
# its files down (moving root's home, with all that the others left in it)
for f in `cat $REL/features.list`; do
	FEAT=$REL/features/$f; export FEAT
	[ -f $FEAT/final.sh ] || continue
	[ -f $STATE/$f.final ] && continue
	say "== feature $f, final step"
	if sh $FEAT/final.sh; then
		say "== feature $f, final step done"
	else
		echo "== feature $f FAILED (final step)"
		[ -n "$FLUSH" ] && kill $FLUSH
		echo "BUILD FAILED $f"
		exit 1
	fi
	touch $STATE/$f.final
done
# the record of what is installed (name version patcher date), for a later
# patcher: this build's features replace their old lines, the rest stay
M=/etc/opt/sp1/features
[ -f /etc/asvfeatures -a ! -f $M ] && mv /etc/asvfeatures $M
{
	echo "# features installed by the ASV patcher: name version patcher date"
	[ -f $M ] && grep -v '^#' $M | while read n rest; do
		grep "^$n " $REL/features.new > /dev/null || echo "$n $rest"
	done
	cat $REL/features.new
} > /tmp/asvfeatures.new
cp /tmp/asvfeatures.new $M && chmod 644 $M
rm -f /tmp/asvfeatures.new
echo "== $M"; cat $M
if [ -n "$LIVE" ]; then
	rm -rf $STATE $REL/features $REL/features.list $REL/features.new $REL/bin $REL/asvsettings $REL/man
	sync
	if [ -n "$LIVEBOOT" ]; then echo "LIVE DONE REBOOT"; else echo "LIVE DONE"; fi
	exit 0
fi
echo "== all features done; restoring /etc/rc2.d/S75rpc and halting"
cp $REL/S75rpc.orig /etc/rc2.d/S75rpc
chmod 744 /etc/rc2.d/S75rpc
rm -rf $STATE $REL/features $REL/run.sh $REL/features.list $REL/S75rpc.orig $REL/asvsettings $REL/man
kill $FLUSH
echo "BUILD DONE"
cat $REL/log > /dev/dsk/c3d0sf
rm -rf $REL
sync; sync
/sbin/init 0
exit 0
