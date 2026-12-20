# users, final step: root's home moves from / to /root.  Last of all, so
# that what the other features left in / (an ssh key, a window manager
# choice) moves too.  root, croot and kroot share the home; daemon, sys
# and the like keep /.
. $FEAT/payload/options
[ "$root_home" = /root ] || exit 0
if grep '^root:[^:]*:[^:]*:[^:]*:[^:]*:/root:' /etc/passwd > /dev/null; then
	echo "users: root's home is /root already"
	exit 0
fi
[ -d /root ] || mkdir /root || exit 1
chown root /root; chgrp sys /root; chmod 755 /root
cd / || exit 1
for e in `ls -a / | egrep '^\.[^.]'`
do	if [ -f "/root/$e" -o -d "/root/$e" ]; then
		echo "users: /root/$e is there already; /$e stays"
		continue
	fi
	mv "/$e" "/root/$e" || exit 1
done
# the stock .profile names ksh's start-up file by its old place
if [ -f /root/.profile ] && grep 'ENV=/\.ksh\.env' /root/.profile > /dev/null; then
	sed 's#ENV=/\.ksh\.env#ENV=$HOME/.ksh.env#' /root/.profile > /tmp/rp.new &&
		cp /tmp/rp.new /root/.profile || exit 1
	rm -f /tmp/rp.new
fi
sed 's#^\(root:[^:]*:[^:]*:[^:]*:[^:]*\):/:#\1:/root:#
s#^\(croot:[^:]*:[^:]*:[^:]*:[^:]*\):/:#\1:/root:#
s#^\(kroot:[^:]*:[^:]*:[^:]*:[^:]*\):/:#\1:/root:#' /etc/passwd > /tmp/passwd.new || exit 1
grep '^root:' /tmp/passwd.new | grep ':/root:' > /dev/null || { echo "users: /etc/passwd not as expected"; exit 1; }
[ `wc -l < /tmp/passwd.new` -eq `wc -l < /etc/passwd` ] || { echo "users: /etc/passwd lost lines"; exit 1; }
cp /tmp/passwd.new /etc/passwd && chmod 444 /etc/passwd || exit 1
rm -f /tmp/passwd.new
grep '^[ck]*root:' /etc/passwd
ls -la /root
echo "users: root's home is /root"
exit 0
