# rsync: the program only (sp1/rsync/install.sh makes it a daemon), in
# /opt/rsync/bin with a link in /opt/sp1/bin, which is on the PATH
D=/opt/rsync
for d in $D $D/bin
do	[ -d $d ] || mkdir $d || exit 1
done
chmod 755 $D $D/bin
rm -f $D/bin/rsync /usr/local/bin/rsync
cp $FEAT/payload/rsync $D/bin/rsync && chmod 755 $D/bin/rsync || exit 1
chown bin $D/bin/rsync; chgrp bin $D/bin/rsync
rm -f /opt/sp1/bin/rsync; ln -s $D/bin/rsync /opt/sp1/bin/rsync || exit 1
/opt/sp1/bin/rsync --version | sed 1q
