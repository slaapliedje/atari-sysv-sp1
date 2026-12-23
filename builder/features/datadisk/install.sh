# datadisk: format the second disk's slices and set up their mounting.
# $FEAT/payload/options has id (the SCSI ID on the machine); slices has a line per
# filesystem: slice (hex digit), sectors, mount point.  The label is
# already on the disk (host.py).
. $FEAT/payload/options
D=c${id}d0
# the disk's nodes: the stock images have them for some IDs only
m=`expr $id \* 256`
for n in 0 1 2 3 4 5 6 7 8 9 a b c d e f
do	[ -b /dev/dsk/${D}s$n ] || mknod /dev/dsk/${D}s$n b 3 $m || exit 1
	[ -c /dev/rdsk/${D}s$n ] || mknod /dev/rdsk/${D}s$n c 3 $m || exit 1
	chmod 600 /dev/dsk/${D}s$n /dev/rdsk/${D}s$n
	m=`expr $m + 1`
done
ls -l /dev/dsk/${D}sf /dev/rdsk/${D}s0
# while the image is built the disk is at SCSI ID 1, whatever ID it gets
# on the machine
B=c1d0
prtvtoc /dev/rdsk/${B}s0 > /tmp/dd.vtoc 2>&1 || { cat /tmp/dd.vtoc; echo "the data disk does not answer"; exit 1; }
grep -v '^\*' /tmp/dd.vtoc
# an earlier build's lines go first
grep -v '[ 	]/data[0-9]*[ 	]' /etc/vfstab > /tmp/vfstab.new
cp /dev/null /tmp/datadisk.conf
while read s n mp
do	echo "mkfs slice $s, $n sectors, for $mp"
	mkfs -F ufs /dev/rdsk/${B}s$s $n > /tmp/dd.mkfs 2>&1 || { tail -5 /tmp/dd.mkfs; echo "mkfs failed"; exit 1; }
	[ -d $mp ] || mkdir $mp || exit 1
	mount -F ufs /dev/dsk/${B}s$s $mp || { echo "cannot mount the new filesystem"; exit 1; }
	chmod 755 $mp
	df -k $mp | tail -1
	umount $mp || exit 1
	# Hatari up to asv-2026-12-23 keeps the last block written, the one with
	# the "clean" mark, until the disk is used again, and loses it when it
	# is stopped: the first boot would then check the whole disk, for
	# minutes. The second fsck reads the disk, which writes the block out
	fsck -F ufs -y /dev/rdsk/${B}s$s < /dev/null > /tmp/dd.fsck 2>&1
	fsck -F ufs -m /dev/rdsk/${B}s$s < /dev/null > /dev/null 2>&1 || { tail -5 /tmp/dd.fsck; echo "the new filesystem is not clean"; exit 1; }
	# by hand "mount /data" works; at boot the rc script does it, so
	# that a boot without the disk is not held up (automnt no)
	echo "/dev/dsk/${D}s$s /dev/rdsk/${D}s$s $mp ufs 2 no -" >> /tmp/vfstab.new
	echo "/dev/dsk/${D}s$s /dev/rdsk/${D}s$s $mp" >> /tmp/datadisk.conf
done < $FEAT/payload/slices
cp /tmp/vfstab.new /etc/vfstab && chmod 644 /etc/vfstab || exit 1
cp /tmp/datadisk.conf /etc/opt/sp1/datadisk.conf && chmod 644 /etc/opt/sp1/datadisk.conf || exit 1
rm -f /etc/datadisk.conf
cp $FEAT/payload/datadisk.init /etc/init.d/datadisk && chmod 744 /etc/init.d/datadisk || exit 1
rm -f /etc/rc2.d/S03datadisk /etc/rc0.d/K85datadisk
ln /etc/init.d/datadisk /etc/rc2.d/S03datadisk && ln /etc/init.d/datadisk /etc/rc0.d/K85datadisk || exit 1
rm -f /tmp/dd.vtoc /tmp/dd.mkfs /tmp/dd.fsck /tmp/vfstab.new /tmp/datadisk.conf
cat /etc/opt/sp1/datadisk.conf
ls -l /etc/rc2.d/S03datadisk
exit 0
