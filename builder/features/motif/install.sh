# motif: Open Motif 2.3.8 through apkg's hook (which amixifies its programs);
# /usr/local/lib/sp1/mwm (x11) starts its mwm once it is there
PATH=/usr/apkg/bin:/opt/amix/bin:$PATH; export PATH
df /opt 2>/dev/null | tail -1
apkg install motif < /dev/null || { echo "apkg install motif failed"; exit 1; }
for f in /opt/amix/X11R6/bin/mwm /opt/amix/X11R6/lib/libXm.so.4; do
	[ -f $f ] || { echo "motif: no $f"; exit 1; }
done
[ -x /usr/local/lib/sp1/mwm ] || { echo "motif: no /usr/local/lib/sp1/mwm (x11)"; exit 1; }
grep '^mwm[ 	]' /etc/X11/wms
df /opt 2>/dev/null | tail -1
exit 0
