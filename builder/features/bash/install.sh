# bash: GNU bash 5.2 in /opt/bash/bin with a link in /opt/sp1/bin, which is
# on the PATH; its manual, formatted, among sp1's pages. The system's own
# bash (2.05b in /usr/local/bin on the base images) and everyone's login
# shell are left alone.
D=/opt/bash
for d in $D $D/bin /opt/sp1/man /opt/sp1/man/cat1
do	[ -d $d ] || mkdir $d || exit 1
done
chmod 755 $D $D/bin
# (a running bash keeps the old file: the new one goes in beside it)
cp $FEAT/payload/bash $D/bin/bash.new && chmod 755 $D/bin/bash.new || exit 1
chown bin $D/bin/bash.new; chgrp bin $D/bin/bash.new
$D/bin/bash.new -c 'test "$((1 << 40))" = 1099511627776' || { echo "bash: the new program does not run"; rm -f $D/bin/bash.new; exit 1; }
mv -f $D/bin/bash.new $D/bin/bash || exit 1
rm -f /opt/sp1/bin/bash; ln -s $D/bin/bash /opt/sp1/bin/bash || exit 1
cp $FEAT/payload/bash.1 /opt/sp1/man/cat1/bash.1 && chmod 644 /opt/sp1/man/cat1/bash.1
# a shell a user may be given (ftpd and chsh-like tools read this list;
# without the file every shell is allowed, so none is made)
if [ -f /etc/shells ]; then
	grep "^$D/bin/bash\$" /etc/shells > /dev/null || echo $D/bin/bash >> /etc/shells
fi
$D/bin/bash --version | sed 1q
