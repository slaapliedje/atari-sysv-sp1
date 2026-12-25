# check: asvcheck in /opt/sp1/bin
B=/opt/sp1/bin
[ -d $B ] || mkdir -p $B || exit 1
rm -f $B/asvcheck
cp $FEAT/payload/asvcheck $B/asvcheck && chmod 755 $B/asvcheck || exit 1
ls -l $B/asvcheck
exit 0
