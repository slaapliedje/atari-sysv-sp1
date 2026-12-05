# asvbuild's run.sh: runs inside ASV at run level 2 (from hook.sh), once
# per boot, until every feature in features.list is done.  Each feature's
# install.sh runs with REL, FEAT (its directory) and STATE set; it may
# touch $STATE/reboot to ask for a reboot (a kernel relink, settings read at
# boot). The reboot waits: a feature whose directory has "anyboot" (boot
# "any" in its feature.json) runs with one still pending, and the reboot
# comes before the first feature that needs the system as it boots. At the
# end a pending reboot is done only if the kernel still needs its relink.
# init starts rc with umask 0: without this every file made here would be
# writable by any user
umask 022
REL=/home/rel; STATE=$REL/state; export REL STATE
[ -d $STATE ] || mkdir $STATE
echo "== asvbuild boot `cat $STATE/boots 2>/dev/null || echo 0` `date`"
expr `cat $STATE/boots 2>/dev/null || echo 0` + 1 > $STATE/boots
for f in `cat $REL/features.list`; do
	[ -f $STATE/$f.done ] && continue
	FEAT=$REL/features/$f; export FEAT
	if [ -f $STATE/reboot -a ! -f $FEAT/anyboot ]; then
		rm -f $STATE/reboot
		echo "== reboot before $f"
		cat $REL/log > /dev/dsk/c3d0sf
		sync; sync
		/sbin/init 6
		exit 0
	fi
	if [ -f $FEAT/install.sh ]; then
		echo "== feature $f"
		if sh $FEAT/install.sh; then
			echo "== feature $f done"
		else
			echo "== feature $f FAILED"
			echo "BUILD FAILED $f"
			exit 1
		fi
	fi
	touch $STATE/$f.done
done
# a relink still pending (/stand/system newer than the kernel): it is done
# here, at one more boot, and not on the user's first
if [ -f $STATE/reboot ]; then
	rm -f $STATE/reboot
	if [ -n "`find /stand/system -newer /stand/unix -print`" ]; then
		echo "== reboot for the kernel's relink"
		cat $REL/log > /dev/dsk/c3d0sf
		sync; sync
		/sbin/init 6
		exit 0
	fi
fi
echo "== all features done; restoring /etc/rc2.d/S75rpc and halting"
cp $REL/S75rpc.orig /etc/rc2.d/S75rpc
chmod 744 /etc/rc2.d/S75rpc
rm -rf $STATE $REL/features $REL/run.sh $REL/features.list $REL/S75rpc.orig
echo "BUILD DONE"
cat $REL/log > /dev/dsk/c3d0sf
rm -rf $REL
sync; sync
/sbin/init 0
exit 0
