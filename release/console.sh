#!/sbin/sh
# /usr/local/lib/sp1/console - init's cx line, run level 4 (sp1 release).
# In run level 4 X11R4's xdm has the TT's own screen. When the boot found
# the ATW800/2, xdm runs X on the card instead (/usr/local/lib/sp1/xdm),
# and this screen is free for a console login; Ctrl+Alt+F10 on the card's
# X screen lends it the keyboard (Xatw; atwkbd gives it back).
# System V 1.1-06's own co line already runs that login in level 4
# (co:1234); only where it does not (co:123) is one started here. Two on
# one screen take the keys in turn, and no password gets through whole.
# Otherwise this only waits, so init has nothing to restart.
umask 022
if [ "`cat /etc/sp1/atw800 2>/dev/null`" = yes -a -x /usr/x11r6/bin/xdm ]; then
	echo "X is on the ATW800/2. Ctrl+Alt+F10 there brings the keyboard to this screen." > /dev/console
	grep '^co:[0-9]*4[0-9]*:respawn:' /etc/inittab > /dev/null ||
		exec /usr/lib/saf/ttymon -g -h -p "Console login: " -m gls,ldterm,ttcompat -d /dev/console -l 9600
fi
# a Nova/Mach64: Xnova keeps the keyboard (it has no Ctrl+Alt+F10)
if [ "`cat /etc/sp1/nova 2>/dev/null`" = yes -a -x /usr/x11r6/bin/Xnova ]; then
	echo "X is on the Nova card. Log in there, or over the network." > /dev/console
fi
# a Crazy Dots II: Xcd2 lends the keyboard as Xatw does
if [ "`cat /etc/sp1/cd2 2>/dev/null`" = yes -a -x /usr/x11r6/bin/Xcd2 ]; then
	echo "X is on the Crazy Dots. Ctrl+Alt+F10 there brings the keyboard to this screen." > /dev/console
	grep '^co:[0-9]*4[0-9]*:respawn:' /etc/inittab > /dev/null ||
		exec /usr/lib/saf/ttymon -g -h -p "Console login: " -m gls,ldterm,ttcompat -d /dev/console -l 9600
fi
while :; do
	sleep 32767
done
