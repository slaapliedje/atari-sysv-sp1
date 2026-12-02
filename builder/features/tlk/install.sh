# tlk: the module, its major, the link devices for root and group tlk
cp $FEAT/payload/tlk /etc/conf/mod.d/tlk && chmod 644 /etc/conf/mod.d/tlk || exit 1
grep '^cdev tlk ' /etc/conf/mod_register > /dev/null || echo 'cdev tlk 42' >> /etc/conf/mod_register
grep '^tlk:' /etc/group > /dev/null || /usr/sbin/groupadd -g 110 tlk || exit 1
rm -f /dev/link0 /dev/link1
mknod /dev/link0 c 42 0 && mknod /dev/link1 c 42 1 || exit 1
chgrp tlk /dev/link0 /dev/link1 && chmod 660 /dev/link0 /dev/link1 || exit 1
ls -l /dev/link0 /dev/link1
exit 0
