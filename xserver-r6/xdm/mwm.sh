#!/sbin/sh
# mwm for the chooser's Motif entry: Motif 2.3.8's (the AMIX package from
# pkg.amigaux.org, run through amx; asvbuild feature motif) when it is
# installed, else the stock OSF/Motif 1.1.1 mwm. Xsession sends both over
# TCP and gives them sp1's app-defaults (mwmcolour).
if [ -x /opt/amix/X11R6/bin/mwm ]
then	m=/opt/amix/X11R6/bin/mwm src=/opt/amix/X11R6/lib/X11/system.mwmrc
else	m=/usr/bin/X11/mwm src=/usr/lib/X11/system.mwmrc
fi
# "Log out..." (ttlogout: log out, restart, shut down) at the end of the
# root menu: your ~/.mwmrc, or else mwm's own menus, copied with that entry
# to ~/.mwmrc-sp1 at every login, which mwm is given as its menu file. A
# menu file that names ttlogout itself is used as it is.
[ -f $HOME/.mwmrc ] && src=$HOME/.mwmrc
rc=$HOME/.mwmrc-sp1
if [ -f $src ] && grep ttlogout $src > /dev/null
then	:
elif [ -f $src ] && sed '/^Menu .*RootMenu/,/^}/s/^}/	 no-label		f.separator\
	"Log out..."		f.exec "ttlogout \&"\
}/' $src > $rc 2>/dev/null && grep ttlogout $rc > /dev/null
then	exec $m -xrm "Mwm*configFile: $rc" "$@"
fi
exec $m "$@"
