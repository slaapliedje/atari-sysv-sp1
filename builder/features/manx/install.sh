# manx: the Manx browser in /opt/manx, its programs linked from /opt/sp1/bin
# (on the PATH); /etc/opt/sp1/profile names the CA bundle (MANX_CAFILE)
P=$FEAT/payload
D=/opt/manx
[ -d /opt ] || mkdir /opt
for d in $D $D/bin $D/share
do	[ -d $d ] || mkdir $d || exit 1
done
chmod 755 $D $D/bin $D/share
put() {	# put FILE DIR MODE (a running program's file can be removed, not overwritten)
	rm -f $2/$1
	cp $P/$1 $2/$1 && chmod $3 $2/$1 || exit 1
}
for p in manx manxtrust manxmail ufetch t425wipe
do	[ -f $P/$p ] || continue
	put $p $D/bin 755
	rm -f /opt/sp1/bin/$p; ln -s $D/bin/$p /opt/sp1/bin/$p || exit 1
done
for p in xmanx xmanxmail
do	[ -f $P/$p ] || continue
	put $p $D/bin 755
	rm -f /opt/sp1/bin/$p; ln -s $D/bin/$p /opt/sp1/bin/$p || exit 1
done
if [ -f $P/xmanx ]
then
	if [ -d /opt/X11R6/bin ]
	then	# the panel: an Internet drawer with the browser in it
		[ -d /etc/X11 ] || mkdir /etc/X11
		[ -d /etc/X11/ttpanel.d ] || mkdir /etc/X11/ttpanel.d
		chmod 755 /etc/X11 /etc/X11/ttpanel.d
		cat > /etc/X11/ttpanel.d/net.manx <<'EOT'
= Internet : mail
Web browser : book : xmanx
EOT
		if [ -f $D/bin/xmanxmail ]
		then	# mail in a window of its own (it asks for the account
			# the first time)
			echo "Mail : mail : xmanxmail" >> /etc/X11/ttpanel.d/net.manx
		elif [ -f $D/bin/manxmail ]
		then	# mail in a terminal; its window stays up when manxmail
			# cannot start (no settings yet: it says what to set)
			cat > $D/bin/mailwin <<'EOT'
#!/bin/sh
# /opt/manx/bin/mailwin - manxmail in the panel's terminal window
/opt/manx/bin/manxmail "$@" || { echo; echo "Press Return to close this window."; read x; }
EOT
			chmod 755 $D/bin/mailwin
			echo "Mail : mail : xterm -title Mail -e /opt/manx/bin/mailwin" >> /etc/X11/ttpanel.d/net.manx
		fi
		chmod 644 /etc/X11/ttpanel.d/net.manx
	fi
fi
# the CA bundle: /etc/opt/sp1/profile sets MANX_CAFILE to it where it is
put cacert.pem $D/share 644
# the ATW800/2's T425, where there is one: its memory zeroed at boot
if [ -f $P/S04t425wipe ] && [ -c /dev/link1 ]
then	rm -f /etc/rc2.d/S04t425wipe
	# the script names /usr/bin; here the program is in $D/bin
	sed "s,/usr/bin/t425wipe,$D/bin/t425wipe,g" $P/S04t425wipe > /etc/rc2.d/S04t425wipe && chmod 744 /etc/rc2.d/S04t425wipe
fi
ls -l $D/bin
exit 0
