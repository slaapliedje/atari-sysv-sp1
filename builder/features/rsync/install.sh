# rsync: the program only (sp1/rsync/install.sh makes it a daemon)
[ -d /usr/local/bin ] || mkdir -p /usr/local/bin || exit 1
cp $FEAT/payload/rsync /usr/local/bin/rsync && chmod 755 /usr/local/bin/rsync || exit 1
chown bin /usr/local/bin/rsync; chgrp bin /usr/local/bin/rsync
/usr/local/bin/rsync --version | sed 1q
