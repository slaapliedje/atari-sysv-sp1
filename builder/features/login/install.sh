# login: the default run level and a serial login, both in /etc/inittab.
# Options come in $FEAT/payload/options: level (2 or 4), port (m1 m2 s1 s2
# or empty), speed (a label of /etc/ttydefs).
. $FEAT/payload/options
echo "level=$level port=$port speed=$speed"
grep '^is:[0-9]*:initdefault:' /etc/inittab > /dev/null || { echo "inittab: no initdefault line"; exit 1; }
# sl is this feature's line; an earlier build's goes first
grep -v '^sl:' /etc/inittab | sed "s/^is:[0-9]*:initdefault:/is:$level:initdefault:/" > /tmp/inittab.new
if [ -n "$port" ]; then
	[ -c /dev/term/$port ] || { echo "no /dev/term/$port on this system"; exit 1; }
	grep "^$speed:" /etc/ttydefs > /dev/null || { echo "/etc/ttydefs has no $speed entry"; exit 1; }
	echo "sl:234:respawn:/usr/lib/saf/ttymon -g -h -p \"`cat /etc/nodename 2>/dev/null` login: \" -d /dev/term/$port -l $speed" >> /tmp/inittab.new
fi
grep "^is:$level:initdefault:" /tmp/inittab.new > /dev/null || { echo "inittab: run level not set"; exit 1; }
cp /tmp/inittab.new /etc/inittab && chmod 644 /etc/inittab && rm -f /tmp/inittab.new || exit 1
grep '^is:\|^sl:\|^co:' /etc/inittab
# The stock X login screen (X11R4's xdm) keeps the X server grabbed while
# it waits for a name: any other X program - one started over telnet, say
# - hangs until somebody logs in.  grabServer false lets go of the server
# once the keyboard is grabbed, as later xdms do by default.
X=/usr/lib/X11/xdm/xdm-config
if [ -f $X ] && grep -i grabServer $X > /dev/null; then
	echo "xdm-config: grabServer already set"
elif [ -f $X ]; then
	echo "DisplayManager*grabServer:	false" >> $X && echo "xdm-config: grabServer false"
fi
exit 0
