#!/sbin/sh
# mwm for the chooser's Motif entry: Motif 2.3.8's (the AMIX package from
# pkg.amigaux.org, run through amx; asvbuild feature motif) when it is
# installed, else the stock OSF/Motif 1.1.1 mwm. Xsession sends both over
# TCP and gives them sp1's app-defaults (mwmcolour).
[ -x /opt/amix/X11R6/bin/mwm ] && exec /opt/amix/X11R6/bin/mwm "$@"
exec /usr/bin/X11/mwm "$@"
