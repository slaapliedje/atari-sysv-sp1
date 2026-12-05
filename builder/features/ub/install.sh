# ub: driver-ub's installer (device nodes, ubtool, /etc/init.d/ub with its
# rc links, /etc/default/ub) with dlm's empty object as the kernel part,
# relinked here; the module goes where /etc/init.d/ub loads it from.
cd $FEAT/payload || exit 1
sh driver/install.sh || exit 1
cp ub.mod /etc/conf/mod.d/ub && chmod 644 /etc/conf/mod.d/ub || exit 1
bus=`cat bus`
if [ -n "$bus" ]
then
	sed "s/^BUS=.*/BUS=$bus/" /etc/default/ub > /tmp/ub.default && cp /tmp/ub.default /etc/default/ub || exit 1
else
	sed "s/^BUS=.*/BUS=/" /etc/default/ub > /tmp/ub.default && cp /tmp/ub.default /etc/default/ub || exit 1
fi
rm -f /tmp/ub.default
grep '^INCLUDE:UB$' /stand/system > /dev/null || exit 1
ls -l /etc/conf/mod.d/ub /dev/ub0 /usr/bin/ubtool /etc/rc2.d/S75ub
grep '^BUS=' /etc/default/ub
# the kernel with ub's rows boots next
touch $STATE/reboot
exit 0
