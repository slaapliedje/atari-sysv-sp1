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
	mkdir -p /.ssh && cp $FEAT/payload/root.key /.ssh/authorized_keys || exit 1
	chmod 700 /.ssh; chmod 600 /.ssh/authorized_keys
	echo "users: root: ssh key installed"
fi
chmod 400 $S; chgrp sys $S 2>/dev/null
rm -f /tmp/shadow.new
echo "users: done"
