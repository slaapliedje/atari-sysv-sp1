# tmod: the MOD player in /opt/sp1/bin
B=/opt/sp1/bin
[ -d $B ] || mkdir -p $B
rm -f $B/tmod
cp $FEAT/payload/tmod $B/tmod && chmod 755 $B/tmod || exit 1
echo "tmod installed"
