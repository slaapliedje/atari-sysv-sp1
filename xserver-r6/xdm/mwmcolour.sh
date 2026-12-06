#!/sbin/sh
# mwmcolour [colour|mono]: which resources Motif's mwm gets in sp1's X
# session (on the ATW800/2). /usr/local/lib/sp1/app-defaults holds
# Mwm.colour (sp1's), Mwm.mono (a copy of the stock file, made for the TT's
# monochrome screen) and Mwm, a copy of one of them, which mwm reads
# (Xsession points XFILESEARCHPATH there). The stock file is not changed.
# Run as root; takes effect at the next login. With no argument: which one
# is in use.
D=/usr/local/lib/sp1/app-defaults
if [ -z "$1" ]; then
	if cmp -s $D/Mwm $D/Mwm.colour; then echo colour
	elif cmp -s $D/Mwm $D/Mwm.mono; then echo mono
	else echo "other (your own $D/Mwm)"; fi
	exit 0
fi
case "$1" in
colour|color)	f=$D/Mwm.colour ;;
mono)		f=$D/Mwm.mono ;;
*)		echo "usage: mwmcolour [colour|mono]" >&2; exit 2 ;;
esac
[ -f $f ] || { echo "mwmcolour: no $f" >&2; exit 1; }
cp $f $D/Mwm && chmod 644 $D/Mwm
