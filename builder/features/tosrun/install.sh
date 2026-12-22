# tosrun: TOS programs as Unix processes, in /opt/sp1/bin
B=/opt/sp1/bin
[ -d $B ] || mkdir -p $B
rm -f $B/tosrun
cp $FEAT/payload/tosrun $B/tosrun && chmod 755 $B/tosrun || exit 1
echo "tosrun installed"
