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
# the root filesystem has little room (77 MB in all), /home has: each
# package's /opt/NAME is a link to /home/sp1/opt/NAME, which pkgadd follows
[ -d /opt ] || mkdir /opt
[ -d /home/sp1 ] || mkdir /home/sp1
[ -d /home/sp1/opt ] || mkdir /home/sp1/opt
while read name file
do	[ -n "$name" ] || continue
	d=`echo $name | tr '[A-Z]' '[a-z]'`
	if [ ! -d /opt/$d -a ! -h /opt/$d ]
	then	[ -d /home/sp1/opt/$d ] || mkdir /home/sp1/opt/$d
		ln -s /home/sp1/opt/$d /opt/$d || exit 1
	fi
	pkgadd -n -a $A -d $P/$file $name < /dev/null > /tmp/games.log 2>&1
	if pkginfo -q $name < /dev/null
	then	echo "games: $name installed"
	else	echo "games: pkgadd of $name failed"; tail -8 /tmp/games.log; rm -f $A; exit 1
	fi
done < $P/list
rm -f $A /tmp/games.log
exit 0
