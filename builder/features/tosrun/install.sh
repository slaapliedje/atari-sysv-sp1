# tosrun: TOS programs as Unix processes, GEM programs on X (tosgem), in
# /opt/sp1/bin; the outline fonts tosgem puts on the X server's font path
P=$FEAT/payload
B=/opt/sp1/bin; F=/opt/sp1/lib/fonts/Speedo
[ -d $B ] || mkdir -p $B || exit 1
[ -d $F ] || mkdir -p $F || exit 1
for f in tosrun tosgem; do
	rm -f $B/$f
	cp $P/$f $B/$f && chmod 755 $B/$f || exit 1
done
cp $P/Speedo/* $F || exit 1
# fonts.scale is already what mkfontdir would make of this directory
cp $F/fonts.scale $F/fonts.dir || exit 1
chmod 755 /opt/sp1/lib /opt/sp1/lib/fonts $F && chmod 644 $F/* || exit 1
[ -f /usr/x11r6/lib/libX11.so.6.1 ] || echo "tosrun: GEM programs need X11R6.3 (the x11 feature), which is not here yet"
echo "tosrun and tosgem installed"
