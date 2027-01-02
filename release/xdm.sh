#!/sbin/sh
# /usr/local/lib/sp1/xdm - the release's xd line in /etc/inittab (sp1
# release).  init reads its entries for the run level before rc2 runs,
# so a line changed by sp1hw would only count from the next boot on;
# this picks the display manager when init starts it instead:
# X11R6.3's xdm on the ATW800/2's Xatw server when the boot found the
# card (/etc/sp1/atw800), on a Nova/Mach64's Xnova when it found one of
# those (/etc/sp1/nova), on a Crazy Dots II's Xcd2 likewise (/etc/sp1/cd2),
# the stock X11R4 one otherwise.
#
# The memory limits, 16 MB of data and of address space by default, soft
# and hard, raised for the sessions xdm starts: a user's program may
# have up to 128 MB (/sbin/sh's ulimit sets both limits; it ignores -H).
# init's umask is 0, and the log below is made before xdm sets its own
umask 022
# init passes on only the zone's names and offsets: the file has the rule
[ -f /etc/TIMEZONE ] && . /etc/TIMEZONE; export TZ
# Xreset's mark for the X server: keep the "shutting down" picture
rm -f /etc/sp1/going-down
chmod o-w /usr/x11r6/lib/X11/xdm/xdm-init.out /usr/lib/X11/xdm/xdm-init.out 2>/dev/null
ulimit -d 131072
ulimit -v 131072
# These X libraries have only TCP, so the display goes by a host name. It
# is localhost: by the machine's own name every program lost the X server
# at once when the network address changed. An Xservers from before
# (NAME:0 local) is changed here; the owner's edits of the rest are kept.
# (/sbin/sh has no "!": hence the empty then)
xs=/usr/x11r6/lib/X11/xdm/Xservers
if [ ! -f $xs ] || grep "^localhost:0 local" $xs > /dev/null; then
	:
elif grep '^[^#]*:0 local' $xs > /dev/null; then
	sed "s/^[^#: ]*:0 local/localhost:0 local/" $xs > $xs.new && cp $xs.new $xs
	rm -f $xs.new
fi
if [ "`cat /etc/sp1/atw800 2>/dev/null`" = yes -a -x /usr/x11r6/bin/xdm ]; then
	# 1280x768 is a Nova mode: where this card's Xatw does not list it,
	# 1024x768 instead of an X server that ends at once
	l=`sed -n 's/^\([^#].*Xatw.*\) -mode 1280x768/\1 -mode 1024x768/p' $xs 2>/dev/null | sed 1q`
	if [ -n "$l" ]; then
		/usr/x11r6/bin/Xatw -listmodes 2>&1 | grep -- '-mode 1280x768 ' > /dev/null ||
		exec /usr/x11r6/bin/xdm -nodaemon -config /usr/x11r6/lib/X11/xdm/xdm-config \
			-server "$l" > /usr/x11r6/lib/X11/xdm/xdm-init.out 2>&1 < /dev/null
	fi
	exec /usr/x11r6/bin/xdm -nodaemon -config /usr/x11r6/lib/X11/xdm/xdm-config > /usr/x11r6/lib/X11/xdm/xdm-init.out 2>&1 < /dev/null
fi
# the Nova: the same set-up with Xnova in place of Xservers' Xatw line
if [ "`cat /etc/sp1/nova 2>/dev/null`" = yes -a -x /usr/x11r6/bin/xdm -a -x /usr/x11r6/bin/Xnova ]; then
	# the mode is Xservers' (the patcher's choice, or the owner's edit),
	# where it is one Xnova has
	m=`sed -n 's/^[^#].* -mode \([0-9]*x[0-9]*\).*/\1/p' $xs 2>/dev/null | sed 1q`
	# (Xnova lists the ones that fit the card's memory as its last
	# start found it; one too big for a card it has not seen yet it
	# turns into 1024x768 itself)
	/usr/x11r6/bin/Xnova -listmodes 2>&1 | grep -- "-mode $m " > /dev/null || m=1024x768
	exec /usr/x11r6/bin/xdm -nodaemon -config /usr/x11r6/lib/X11/xdm/xdm-config \
		-server "localhost:0 local /usr/x11r6/bin/Xnova :0 -mode $m" \
		> /usr/x11r6/lib/X11/xdm/xdm-init.out 2>&1 < /dev/null
fi
# the Crazy Dots II: Xcd2, in the modes that fit the card's 1 MB
if [ "`cat /etc/sp1/cd2 2>/dev/null`" = yes -a -x /usr/x11r6/bin/xdm -a -x /usr/x11r6/bin/Xcd2 ]; then
	m=`sed -n 's/^[^#].* -mode \([0-9]*x[0-9]*\).*/\1/p' $xs 2>/dev/null | sed 1q`
	case "$m" in
	640x480|800x600|1024x768|1152x864)	;;
	*)	m=1024x768 ;;
	esac
	exec /usr/x11r6/bin/xdm -nodaemon -config /usr/x11r6/lib/X11/xdm/xdm-config \
		-server "localhost:0 local /usr/x11r6/bin/Xcd2 :0 -mode $m" \
		> /usr/x11r6/lib/X11/xdm/xdm-init.out 2>&1 < /dev/null
fi
exec /usr/bin/X11/xdm -nodaemon > /usr/lib/X11/xdm/xdm-init.out 2>&1 < /dev/null
