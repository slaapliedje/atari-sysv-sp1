# ircii: ircII in /opt/ircii, irc linked from /opt/sp1/bin (on the PATH)
P=$FEAT/payload
D=/opt/ircii
[ -d /opt ] || mkdir /opt
# a running irc keeps its own copy: the old tree is moved, not written over
rm -rf $D.old
[ -d $D ] && mv $D $D.old
(cd /opt && tar xf $P/ircii.tar) || exit 1
chmod 755 $D
rm -rf $D.old
rm -f /opt/sp1/bin/irc; ln -s $D/bin/irc /opt/sp1/bin/irc || exit 1
# the stock layout's /usr/bin/irc (the asv-ircii package's link), if any
[ -h /usr/bin/irc ] && { rm -f /usr/bin/irc; ln -s $D/bin/irc /usr/bin/irc; }
if [ -d /opt/X11R6/bin ]
then	[ -d /etc/X11 ] || mkdir /etc/X11
	[ -d /etc/X11/ttpanel.d ] || mkdir /etc/X11/ttpanel.d
	chmod 755 /etc/X11 /etc/X11/ttpanel.d
	cat > /etc/X11/ttpanel.d/net.irc <<'EOT'
= Internet : mail
IRC chat : term : xterm -T IRC -e irc
EOT
	chmod 644 /etc/X11/ttpanel.d/net.irc
fi
ls -l $D/bin /opt/sp1/bin/irc
$D/bin/irc -v 2>&1 | head -2
exit 0
