# install.sh - dhcpc on ASV: the client, its rc script and links, and the
# device file that turns it on.  Run as root in this directory:
#   sh install.sh [/dev/en0 | /dev/nu0 | off]
# Default /dev/en0 (the DaynaPORT).  "off" keeps the files but removes
# /etc/inet/dhcpc.dev: the static address is used again.  DHCPC_BIN=dir
# puts the client elsewhere than /usr/local/bin (the patcher:
# /etc/opt/sp1/boot, on the root filesystem with the rest the boot needs).
cd "`dirname $0`" || exit 1
DEV=${1:-/dev/en0}
if [ ! -f dhcpc ]; then
	cc -O -o dhcpc dhcpc.c || { echo "dhcpc: build failed"; exit 1; }
fi
B=${DHCPC_BIN:-/usr/local/bin}
[ -d $B ] || mkdir -p $B
rm -f $B/dhcpc
cp dhcpc $B/dhcpc && chmod 755 $B/dhcpc
cp dhcpc.init /etc/init.d/dhcpc && chmod 744 /etc/init.d/dhcpc
rm -f /etc/rc2.d/S68dhcpc /etc/rc2.d/S71dhcpc
ln /etc/init.d/dhcpc /etc/rc2.d/S68dhcpc
ln /etc/init.d/dhcpc /etc/rc2.d/S71dhcpc
if [ "$DEV" = off ]; then
	rm -f /etc/inet/dhcpc.dev
	echo "dhcpc installed, off: the static address in /etc/inet/hosts.net is used"
else
	echo "$DEV" > /etc/inet/dhcpc.dev
	echo "dhcpc installed: at boot $DEV gets its address from DHCP"
fi
