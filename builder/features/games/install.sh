# games: asv-games' packages, with pkgadd
P=$FEAT/payload
A=/tmp/games.adm
cat > $A <<'EOT'
mail=
instance=overwrite
partial=nocheck
runlevel=nocheck
idepend=nocheck
rdepend=nocheck
space=nocheck
setuid=nocheck
conflict=nocheck
action=nocheck
basedir=default
EOT
# where the packages put their Games drawer entries (the panel reads it)
[ -d /etc/X11 ] || mkdir /etc/X11
[ -d /etc/X11/ttpanel.d ] || mkdir /etc/X11/ttpanel.d
chmod 755 /etc/X11 /etc/X11/ttpanel.d
# each package installs under /opt/NAME (/opt is a filesystem of its own,
# the optfs feature); an older patcher made that a link to
# /home/sp1/opt/NAME: those files move over
[ -d /opt ] || mkdir /opt
while read name file
do	[ -n "$name" ] || continue
	d=`echo $name | tr '[A-Z]' '[a-z]'`
	if [ -h /opt/$d ]
	then	rm -f /opt/$d; mkdir /opt/$d || exit 1
		if [ -d /home/sp1/opt/$d ]
		then	echo "games: moving /home/sp1/opt/$d to /opt/$d"
			(cd /home/sp1/opt/$d && find . -depth -print | cpio -pdm /opt/$d) || exit 1
			rm -rf /home/sp1/opt/$d
		fi
	fi
	pkgadd -n -a $A -d $P/$file $name < /dev/null > /tmp/games.log 2>&1
	if pkginfo -q $name < /dev/null
	then	echo "games: $name installed"
	else	echo "games: pkgadd of $name failed"; tail -8 /tmp/games.log; rm -f $A; exit 1
	fi
done < $P/list
rm -f $A /tmp/games.log
rmdir /home/sp1/opt /home/sp1 2>/dev/null
exit 0
