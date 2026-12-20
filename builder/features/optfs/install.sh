# optfs: make the filesystem on the new slice and mount it at /opt, with
# what /opt held before moved over.  The slice is in the label already
# (host.py); $FEAT/payload/options says which and how big.
. $FEAT/payload/options
B=/dev/dsk/c0d0s$slice
R=/dev/rdsk/c0d0s$slice
if grep "^$B[ 	]" /etc/vfstab > /dev/null; then
	echo "optfs: $B is in /etc/vfstab already; nothing to do"
	df -k /opt | tail -1
	exit 0
fi
[ -b $B ] || mknod $B b 3 $slice || exit 1
[ -c $R ] || mknod $R c 3 $slice || exit 1
prtvtoc /dev/rdsk/c0d0s0 > /tmp/of.vtoc 2>&1 || { cat /tmp/of.vtoc; exit 1; }
grep -v '^\*' /tmp/of.vtoc
echo "mkfs slice $slice, $sectors sectors, for /opt"
mkfs -F ufs $R $sectors > /tmp/of.mkfs 2>&1 || { tail -5 /tmp/of.mkfs; echo "mkfs failed"; exit 1; }
[ -d /opt ] || mkdir /opt || exit 1
mkdir /tmp/of.mnt || exit 1
mount -F ufs $B /tmp/of.mnt || { echo "cannot mount the new filesystem"; exit 1; }
# what is under /opt now goes to the new filesystem, then leaves the old
if [ "`ls -a /opt | egrep -v '^\.\.?$' | wc -l`" -gt 0 ]; then
	(cd /opt && find . -depth -print | cpio -pdm /tmp/of.mnt) || { umount /tmp/of.mnt; echo "copying /opt failed"; exit 1; }
	for e in `ls -a /opt | egrep -v '^\.\.?$'`
	do	rm -rf "/opt/$e"
	done
fi
chmod 755 /tmp/of.mnt
umount /tmp/of.mnt || exit 1
rmdir /tmp/of.mnt
echo "$B $R /opt    ufs    1        yes     -" >> /etc/vfstab || exit 1
mount /opt || { echo "cannot mount /opt"; exit 1; }
# (no df here: while the image is built /etc/mnttab is not kept, and df
# goes by it)
ls -l /opt
rm -f /tmp/of.vtoc /tmp/of.mkfs
# the features that need the system as it boots get it with /opt mounted
# from /etc/vfstab (and known to /etc/mnttab)
touch $STATE/reboot
exit 0
