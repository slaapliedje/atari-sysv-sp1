# manx: the Manx browser in /opt/manx, linked from where programs are looked for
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
	rm -f /usr/bin/$p; ln -s $D/bin/$p /usr/bin/$p || exit 1
done
X=
for d in /opt/X11R6/bin /usr/x11r6/bin
do	[ -d $d ] && { X=$d; break; }
done
if [ -f $P/xmanx ]
then	put xmanx $D/bin 755
	if [ -n "$X" ]
	then	rm -f $X/xmanx; ln -s $D/bin/xmanx $X/xmanx || exit 1
		# the panel: an Internet drawer with the browser in it
		[ -d /etc/X11 ] || mkdir /etc/X11
		[ -d /etc/X11/ttpanel.d ] || mkdir /etc/X11/ttpanel.d
		chmod 755 /etc/X11 /etc/X11/ttpanel.d
		cat > /etc/X11/ttpanel.d/net.manx <<'EOT'
= Internet : mail
Web browser : book : xmanx
EOT
		chmod 644 /etc/X11/ttpanel.d/net.manx
	else	echo "manx: no X here: xmanx is in $D/bin, not linked"
	fi
fi
# the CA bundle, where Manx looks without being told
put cacert.pem $D/share 644
for d in /usr/local /usr/local/share /usr/local/share/manx
do	[ -d $d ] || mkdir $d || exit 1
done
rm -f /usr/local/share/manx/cacert.pem
ln -s $D/share/cacert.pem /usr/local/share/manx/cacert.pem || exit 1
# the ATW800/2's T425, where there is one: its memory zeroed at boot
if [ -f $P/S04t425wipe ] && [ -c /dev/link1 ]
then	rm -f /etc/rc2.d/S04t425wipe
	cp $P/S04t425wipe /etc/rc2.d/S04t425wipe && chmod 744 /etc/rc2.d/S04t425wipe
fi
/usr/bin/manx -v 2>&1 | head -1
ls -l $D/bin
exit 0
