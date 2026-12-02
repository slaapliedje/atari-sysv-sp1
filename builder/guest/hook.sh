# asvbuild's hook: stands in for /etc/rc2.d/S75rpc on the image being
# built, only while it is built.  SCSI 2 holds the payload tar (rel/...),
# SCSI 3 takes the log.  run.sh may reboot (a kernel relink) and runs
# again at the next boot, where it picks up at the first feature not done;
# the log of every boot is kept and repeated so the PC sees all of it.
case "$1" in
start)
	[ -f /home/rel/run.sh ] || { cd /home && tar xf /dev/rdsk/c2d0sf; }
	[ -f /home/rel/run.sh ] || exit 0
	[ -f /home/rel/log ] || cp /dev/null /home/rel/log
	sh /home/rel/run.sh >> /home/rel/log 2>&1
	[ -f /home/rel/log ] && cat /home/rel/log > /dev/dsk/c3d0sf
	;;
esac
exit 0
