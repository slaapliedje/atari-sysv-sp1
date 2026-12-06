# mwminstall.sh DIR colour|mono: puts mwm.sh, mwmcolour and the Mwm
# resources (sp1's Mwm.colour from DIR, the stock file kept as Mwm.mono) in
# place; used by the card build (stage2) and asvbuild's x11 feature
S=$1; D=/usr/local/lib/sp1/app-defaults
[ -d $D ] || mkdir -p $D || exit 1
cp $S/Mwm.colour $D/Mwm.colour || exit 1
if [ ! -f $D/Mwm.mono ]; then
	for m in /usr/lib/X11/app-defaults/Mwm /home/rootshadow/lib/X11/app-defaults/Mwm; do
		[ -f $m ] && { cp $m $D/Mwm.mono || exit 1; break; }
	done
fi
chmod 644 $D/Mwm.*
cp $S/mwm.sh /usr/local/lib/sp1/mwm && chmod 755 /usr/local/lib/sp1/mwm || exit 1
cp $S/mwmcolour.sh /usr/bin/mwmcolour && chmod 755 /usr/bin/mwmcolour || exit 1
/usr/bin/mwmcolour $2 || exit 1
echo "mwm resources: `/usr/bin/mwmcolour`"
