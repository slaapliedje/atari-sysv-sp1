# users: passwords (as DES crypt hashes, made on the PC) and an account.
# Options in $FEAT/payload/options.  /sbin/sh: no "!", no functions with
# local variables; sed with # as its delimiter (crypt hashes have "/").
. $FEAT/payload/options
S=/etc/shadow
sethash() {	# login hash
	grep "^$1:" $S > /dev/null || return 0
	sed "s#^$1:[^:]*:#$1:$2:#" $S > /tmp/shadow.new && cp /tmp/shadow.new $S || exit 1
	echo "users: $1: password set"
}
if [ -n "$root_hash" ]; then
	for l in root croot kroot setup; do sethash $l "$root_hash"; done
fi
if [ "$guest" = lock ]; then
	sethash guest '*LK*'
fi
if [ -n "$user" ]; then
	if grep "^$user:" /etc/passwd > /dev/null; then
		echo "users: $user is there already"
	else
		[ -x "$shell" ] || echo "users: WARNING: $shell is not on this system; the login will fail until it is"
		/usr/sbin/useradd -g 1 -d /home/$user -m -s "$shell" -c "$full_name" $user || exit 1
		echo "users: $user added, home /home/$user"
	fi
	if [ -n "$user_hash" ]; then
		sethash $user "$user_hash"
	fi
	if [ -f $FEAT/payload/user.key ]; then
		mkdir -p /home/$user/.ssh && cp $FEAT/payload/user.key /home/$user/.ssh/authorized_keys || exit 1
		chmod 700 /home/$user/.ssh; chmod 600 /home/$user/.ssh/authorized_keys
		chown -R $user /home/$user/.ssh; chgrp -R other /home/$user/.ssh
		echo "users: $user: ssh key installed"
	fi
fi
if [ -f $FEAT/payload/root.key ]; then
	# where root's home is now (/root once final.sh has moved it)
	rh=`awk -F: '$1 == "root" { print $6 }' /etc/passwd`
	case "$rh" in /) rh= ;; esac
	{ [ -d $rh/.ssh ] || mkdir -p $rh/.ssh; } && cp $FEAT/payload/root.key $rh/.ssh/authorized_keys || exit 1
	chmod 700 $rh/.ssh; chmod 600 $rh/.ssh/authorized_keys
	echo "users: root: ssh key installed"
fi
chmod 400 $S; chgrp sys $S 2>/dev/null
# System Maintenance Mode (Delete at the start) has only the root
# filesystem.  A root whose shell is elsewhere (bash in /opt or
# /usr/local) got "No shell" there and no way in: maint gives root the
# stock /sbin/sh for that session and puts the shell back after it.
[ -d /etc/opt/sp1/boot ] || mkdir -p /etc/opt/sp1/boot || exit 1
cat > /etc/opt/sp1/boot/maint <<'EOT'
#!/sbin/sh
# maint - System Maintenance Mode with a shell that is there (sp1 builder,
# users feature).  /etc/sysinit runs it in place of /etc/sulogin, and
# "maint restore" at every start in case the last session ended in a reset.
PATH=/sbin:/usr/sbin:/usr/bin; export PATH
K=/etc/opt/sp1/rootshell.maint
restore() {
	[ -f $K ] || return 0
	rs=`cat $K`
	cur=`sed -n 's/^root:.*:\([^:]*\)$/\1/p' /etc/passwd`
	if [ -n "$rs" -a -z "$cur" ]; then
		sed "s#^\(root:.*:\)\$#\1$rs#" /etc/passwd > /etc/passwd.maint && cp /etc/passwd.maint /etc/passwd
		rm -f /etc/passwd.maint
	fi
	rm -f $K
}
case "$1" in restore) restore; exit 0 ;; esac
restore
rs=`sed -n 's/^root:.*:\([^:]*\)$/\1/p' /etc/passwd`
if [ -n "$rs" -a ! -x "$rs" ]; then
	echo "root's shell, $rs, is not on the root filesystem, the only one"
	echo "mounted here: /sbin/sh for System Maintenance Mode."
	echo "$rs" > $K
	sed "s#^\(root:.*:\)[^:]*\$#\1#" /etc/passwd > /etc/passwd.maint && cp /etc/passwd.maint /etc/passwd
	rm -f /etc/passwd.maint
	/etc/sulogin; rc=$?
	restore
	exit $rc
fi
exec /etc/sulogin
EOT
chmod 755 /etc/opt/sp1/boot/maint
if grep '&& /etc/sulogin </dev/console' /etc/sysinit > /dev/null && grep '^OLDRUNLEVEL=' /etc/sysinit > /dev/null; then
	[ -f /etc/sysinit.pre-sp1 ] || cp /etc/sysinit /etc/sysinit.pre-sp1
	sed -e 's#&& /etc/sulogin </dev/console#\&\& /etc/opt/sp1/boot/maint </dev/console#' \
	    -e '/^OLDRUNLEVEL=/i\
[ -f /etc/opt/sp1/rootshell.maint ] \&\& /etc/opt/sp1/boot/maint restore' /etc/sysinit > /tmp/sysinit.new
	grep '/etc/opt/sp1/boot/maint </dev/console' /tmp/sysinit.new > /dev/null &&
		cp /tmp/sysinit.new /etc/sysinit || { echo "users: /etc/sysinit not changed as expected"; exit 1; }
	rm -f /tmp/sysinit.new
	grep maint /etc/sysinit
elif grep '/etc/opt/sp1/boot/maint' /etc/sysinit > /dev/null; then
	echo "users: /etc/sysinit has maint already"
else
	echo "users: /etc/sysinit is not the stock one: System Maintenance Mode left as it is"
fi
rm -f /tmp/shadow.new
echo "users: done"
