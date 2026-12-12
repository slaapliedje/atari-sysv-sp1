# stage2.sh - the second half of the release build, run as root over
# telnet on the new disk's first boot (release/build.py): the userland.
# /rel came over from the stock copy with the root file system.
PATH=/sbin:/usr/sbin:/usr/bin:/usr/ccs/bin:/etc:/usr/local/bin; export PATH
# init starts the rc scripts with umask 0: without this every file made
# here would be writable by any user
umask 022
ulimit -f 4194303		# root's 16 MB file limit would stop the X trees
die() { echo "STAGE2 FAILED: $*"; sync; sync; exit 1; }
echo "== stage 2 `date`"
uname -a
ifconfig en0
df -t /
echo "== the rest of the payload (SCSI 2)"
(cd / && tar xf /dev/rdsk/c2d0sf rel/files rel/manx) || die "payload tar"
ls -l /rel/files
echo "== AMIX's shared libraries -> /usr/amx"
(cd /usr && tar xf /rel/files/amx.tar) || die amx.tar
# tar keeps the owner the archive was made by (a uid ASV doesn't have):
# owned like the stock libraries in /usr/lib
chown -R bin /usr/amx && chgrp -R bin /usr/amx && chmod 755 /usr/amx || die "amx owner"
# AMIX programs' own login records (amixify points them here: AMIX's struct
# utmp is 36 bytes, ASV's 40)
[ -d /var/amx ] || mkdir /var/amx || die /var/amx
for f in utmp utmpx wtmp wtmpx
do	[ -f /var/amx/$f ] || cp /dev/null /var/amx/$f || die /var/amx
done
chmod 755 /var/amx; chmod 644 /var/amx/*
ls /usr/amx
echo "== apkg"
cd /rel/sp1/amix || die "cd amix"
sh apkg-setup.sh /rel/files/APKGENG.pkg /rel/files/APKG.pkg || die apkg-setup
cat /etc/apkg.conf
apkg update || die "apkg update"
# one by one: a package that would install outside /opt/amix (patch) is
# refused by the hook, and apkg stops at the first refusal
for pk in gzip less grep make tar zlib acompat; do
	apkg install $pk || echo "apkg: $pk not installed"
done
apkg list
echo "== bash, vim, nano, mtools"
[ -d /usr/local/bin ] || mkdir -p /usr/local/bin
cp /rel/files/bash /usr/local/bin/bash && chmod 755 /usr/local/bin/bash || die bash
grep "^/usr/local/bin/bash" /etc/shells > /dev/null || echo /usr/local/bin/bash >> /etc/shells
(cd / && /opt/amix/bin/gzip -dc /rel/files/vim.tar.gz | tar xf -) || die vim
(cd / && tar xf /rel/files/nano.tar) || die nano
(cd / && tar xf /rel/files/mtools.tar) || die mtools
ls -l /usr/local/bin/bash /usr/local/bin/vim /usr/local/bin/nano /usr/local/bin/mtools
echo "== Manx"
(cd /rel/manx && X11BIN=/usr/bin/X11 sh install.sh) || die "manx install"
[ -d /usr/local/share/manx ] || mkdir -p /usr/local/share/manx
cp /rel/files/cacert.pem /usr/local/share/manx/cacert.pem || die cacert
chmod 644 /usr/local/share/manx/cacert.pem
cp /rel/manx-profile /etc/profile.manx && chmod 644 /etc/profile.manx || die "manx profile"
grep "profile.manx" /etc/profile > /dev/null || echo '[ -r /etc/profile.manx ] && . /etc/profile.manx' >> /etc/profile
echo "== rsync, ttntp (and the clock from the network at boot: S99ttntp), the US zones' dates"
cp /rel/files/rsync /usr/local/bin/rsync && chmod 755 /usr/local/bin/rsync || die rsync
cp /rel/files/ttntp /usr/local/bin/ttntp && chmod 755 /usr/local/bin/ttntp || die ttntp
cp /rel/files/S99ttntp /etc/rc2.d/S99ttntp && chmod 744 /etc/rc2.d/S99ttntp || die S99ttntp
# the US zones with today's daylight-time dates (the 1991 files have the 1987
# ones), and the stock zone, US Eastern, by the name that has libc read its
# file: a plain TZ=EST5EDT gets libc's built-in 1987 dates
/usr/sbin/zic -d /usr/lib/locale/TZ /rel/files/usa.zic || die zic
sed 's/^TZ=EST5EDT$/TZ=:US\/Eastern/' /etc/TIMEZONE > /tmp/TIMEZONE.new
grep '^TZ=:US/Eastern$' /tmp/TIMEZONE.new > /dev/null && cp /tmp/TIMEZONE.new /etc/TIMEZONE || die TIMEZONE
rm -f /tmp/TIMEZONE.new
echo "== NetHack (pkgadd: /opt/nethack, /usr/bin/nethack, /var/opt/nethack)"
printf 'mail=\ninstance=overwrite\npartial=nocheck\nrunlevel=nocheck\nidepend=nocheck\nrdepend=nocheck\nspace=nocheck\nsetuid=nocheck\nconflict=nocheck\naction=nocheck\nbasedir=default\n' > /tmp/admin.nh
pkgadd -n -a /tmp/admin.nh -d /rel/files/nethack.pkg NETHACK || die "pkgadd NETHACK"
rm -f /tmp/admin.nh
pkgchk NETHACK || die "pkgchk NETHACK"
echo "== X11R6.3 and XView for the ATW800/2 (used when the card is there)"
(cd /usr && cpio -icdum < /rel/files/xtrees.cpio) || die "X trees"
ls /usr/x11r6/bin/Xatw /usr/x11r6/bin/xdm /usr/openwin/bin/olwm || die "X trees incomplete"
# sp1's Xstartup over the one in the trees (it clears stale cookies)
cp /rel/files/Xstartup /usr/x11r6/lib/X11/xdm/Xstartup && chmod 775 /usr/x11r6/lib/X11/xdm/Xstartup || die Xstartup
# ... and sp1's Xservers: 1024x768 in 256 colours, which a card set up for
# 2 MB can show too (the TT's own runs -depth 32, which needs 4 MB)
cp /rel/files/Xservers /usr/x11r6/lib/X11/xdm/Xservers && chmod 644 /usr/x11r6/lib/X11/xdm/Xservers || die Xservers
# ... and sp1's xdm-config: a longer wait for Xatw to answer
cp /rel/files/xdm-config /usr/x11r6/lib/X11/xdm/xdm-config && chmod 644 /usr/x11r6/lib/X11/xdm/xdm-config || die xdm-config
# atwconf, the screen mode in a dialog, and sp1's Xsetup_0, whose Keep
# prompt after a change brings the mode before back by itself
cp /rel/files/atwconf /usr/x11r6/bin/atwconf && chmod 755 /usr/x11r6/bin/atwconf || die atwconf
# ... and ttpanel newer than the trees' (its Screen button; the tab that
# moves, folds and locks it)
cp /rel/files/ttpanel /usr/x11r6/bin/ttpanel && chmod 755 /usr/x11r6/bin/ttpanel || die ttpanel
cp /rel/files/Xsetup_0 /usr/x11r6/lib/X11/xdm/Xsetup_0 && chmod 775 /usr/x11r6/lib/X11/xdm/Xsetup_0 || die Xsetup_0
# Xatw with Ctrl+Alt+F10: the keyboard lent to the console on the TT's own
# screen (its login: init's cx line below); atwkbd gives it back
cp /rel/files/Xatw /usr/x11r6/bin/Xatw && chmod 755 /usr/x11r6/bin/Xatw || die Xatw
# Xnova, for a Nova/Mach64 (sp1hw finds the card, xdm.sh starts it)
if [ -f /rel/files/Xnova ]; then
	cp /rel/files/Xnova /usr/x11r6/bin/Xnova && chmod 755 /usr/x11r6/bin/Xnova || die Xnova
fi
cp /rel/files/atwkbd.sh /usr/bin/atwkbd && chmod 755 /usr/bin/atwkbd || die atwkbd
# the window manager: Xsession starts the one picked on the login screen
# (wmchooser), else ~/.wm, else /etc/X11/wm (setwm sets both), from the
# list in /etc/X11/wms; twm gets a menu
cp /rel/files/Xsession /usr/x11r6/lib/X11/xdm/Xsession && chmod 775 /usr/x11r6/lib/X11/xdm/Xsession || die Xsession
cp /rel/files/wmchooser /usr/x11r6/lib/X11/xdm/wmchooser && chmod 755 /usr/x11r6/lib/X11/xdm/wmchooser || die wmchooser
[ -d /etc/X11 ] || mkdir /etc/X11
cp /rel/files/wms /etc/X11/wms && chmod 644 /etc/X11/wms || die wms
echo olvwm > /etc/X11/wm && chmod 644 /etc/X11/wm || die "default wm"
cp /rel/files/setwm.sh /usr/bin/setwm && chmod 755 /usr/bin/setwm || die setwm
# Motif's mwm: /usr/local/lib/sp1/mwm for the chooser, and colour
# resources (the stock monochrome file kept beside them; mwmcolour switches)
[ -d /usr/local/lib/sp1 ] || mkdir -p /usr/local/lib/sp1
sh /rel/files/mwminstall.sh /rel/files colour || die "mwm resources"
[ -d /usr/x11r6/lib/X11/twm ] || mkdir /usr/x11r6/lib/X11/twm
cp /rel/files/system.twmrc /usr/x11r6/lib/X11/twm/system.twmrc && chmod 644 /usr/x11r6/lib/X11/twm/system.twmrc || die twmrc
# JWM (xserver-r6/jwm): a taskbar along the top, the same menu as twm
cp /rel/files/jwm /usr/x11r6/bin/jwm && chmod 755 /usr/x11r6/bin/jwm || die jwm
[ -d /usr/x11r6/lib/X11/jwm ] || mkdir /usr/x11r6/lib/X11/jwm
cp /rel/files/system.jwmrc /usr/x11r6/lib/X11/jwm/system.jwmrc && chmod 644 /usr/x11r6/lib/X11/jwm/system.jwmrc || die jwmrc
# earlier builds and copies the trees brought along from the TT they were
# taken from
for f in x11r6/bin/Xatw.acc x11r6/bin/Xatw.new x11r6/bin/Xatw.pre-bib x11r6/bin/Xatw.pre-vt \
	 x11r6/bin/Xatw.vt1 x11r6/bin/ttpanel.old x11r6/bin/ttpanel.old2 x11r6/bin/xterm.dupecho \
	 openwin/bin/olvwm.pre-panel openwin/lib/openwin-menu.pre-panel; do
	rm -f /usr/$f
done
echo "== the hardware detection at boot (sp1hw), swap to match the memory"
cp /rel/files/sp1hw /etc/init.d/sp1hw && chmod 744 /etc/init.d/sp1hw || die sp1hw
rm -f /etc/rc2.d/S06sp1hw; ln /etc/init.d/sp1hw /etc/rc2.d/S06sp1hw
cp /rel/files/swapfile.init /etc/init.d/swapfile && chmod 744 /etc/init.d/swapfile || die swapfile
rm -f /etc/rc2.d/S03swapfile /etc/rc0.d/K99swapfile
ln /etc/init.d/swapfile /etc/rc2.d/S03swapfile; ln /etc/init.d/swapfile /etc/rc0.d/K99swapfile
# in.rwhod stopped before the network goes, or it keeps /var busy at umountall
cp /rel/files/rwhod.init /etc/init.d/rwhod && chmod 744 /etc/init.d/rwhod || die rwhod
rm -f /etc/rc0.d/K68rwhod; ln /etc/init.d/rwhod /etc/rc0.d/K68rwhod || die rwhod
# the swap file for the most memory the kernel takes (260 MB), made here
# and not at the first boot; swapfile removes it on a smaller machine.
# Every block written: a swap file can have no holes
rm -f /home/swapfile
/usr/bin/dd if=/dev/zero of=/home/swapfile bs=1048576 count=260 2>&1 || die "swap file"
chmod 600 /home/swapfile && chgrp root /home/swapfile || die "swap file mode"
ls -l /home/swapfile
cp /rel/files/tprobe /usr/local/bin/tprobe && chmod 755 /usr/local/bin/tprobe || die tprobe
# the display manager is picked when init starts it (init reads inittab
# before rc2 runs, so sp1hw cannot change the line for the same boot)
[ -d /usr/local/lib/sp1 ] || mkdir -p /usr/local/lib/sp1
cp /rel/files/xdm.sh /usr/local/lib/sp1/xdm && chmod 755 /usr/local/lib/sp1/xdm || die "sp1 xdm"
sed 's|^xd:4:respawn:.*|xd:4:respawn:/usr/local/lib/sp1/xdm|' /etc/inittab > /tmp/inittab && cp /tmp/inittab /etc/inittab || die inittab
grep "^xd:4:respawn:/usr/local/lib/sp1/xdm$" /etc/inittab > /dev/null || die "inittab xd line"
# the TT's own screen keeps a console login in run level 4 when X is on
# the card (the stock co line is for 1-3 only)
cp /rel/files/console.sh /usr/local/lib/sp1/console && chmod 755 /usr/local/lib/sp1/console || die "sp1 console"
grep -v '^cx:' /etc/inittab > /tmp/inittab && echo 'cx:4:respawn:/usr/local/lib/sp1/console' >> /tmp/inittab && cp /tmp/inittab /etc/inittab || die "inittab cx"
grep "^cx:4:respawn:/usr/local/lib/sp1/console$" /etc/inittab > /dev/null || die "inittab cx line"
rm -f /tmp/inittab
echo "== xatwrun, setboot, the test programs (/usr/local/lib/sp1/tests)"
cp /rel/files/xatwrun /usr/local/bin/xatwrun && chmod 755 /usr/local/bin/xatwrun || die xatwrun
cp /rel/files/tests/setboot /usr/local/bin/setboot && chmod 755 /usr/local/bin/setboot || die setboot
rm -rf /usr/local/lib/sp1/tests; mkdir -p /usr/local/lib/sp1/tests || die "tests dir"
cp /rel/files/tests/* /usr/local/lib/sp1/tests/ || die "tests"
rm -f /usr/local/lib/sp1/tests/setboot
chmod 755 /usr/local/lib/sp1/tests/*; chmod 644 /usr/local/lib/sp1/tests/README
ls /usr/local/lib/sp1/tests | wc -l
echo auto > /etc/inet/sp1net
# the 16 MB per-process data limit made sense with 4 MB of ST-RAM; the
# kernel now takes all the TT-RAM, with swap to match
grep "ulimit -v" /etc/profile > /dev/null || echo 'ulimit -d 131072 2>/dev/null; ulimit -v 131072 2>/dev/null' >> /etc/profile
echo "== NetUSBee helper"
[ -d /usr/local/lib/netusbee ] || mkdir -p /usr/local/lib/netusbee
cp /rel/sp1/driver-nu/nuup.sh /rel/sp1/driver-nu/strcf.nu /usr/local/lib/netusbee/ || die nuup
chmod 755 /usr/local/lib/netusbee/nuup.sh && chmod 644 /usr/local/lib/netusbee/strcf.nu || die "nuup modes"
echo "== modes: nothing root runs or reads writable by any user"
# the X trees' archive has two files any user could write
find /usr/x11r6 /usr/openwin -type f -perm -0002 -exec chmod o-w {} \;
# and the stock image leaves the X11R4 clients' directory (a root X
# session runs them) and bootpref open to every user (bootpref's group
# is other, every new user's group)
chmod go-w /usr/sbin/bootpref && chmod o-w /usr/bin/X11/ || die "stock modes"
# the payload's archives bring /usr/local, its bin and share as 775 and
# /usr in group root: back to the stock modes
chmod 755 /usr/local /usr/local/bin /usr/local/share && chgrp sys /usr /usr/local/share || die "usr modes"
echo "== a first look"
/usr/bin/manx -v 2>&1 | head -2
/usr/local/bin/vim --version 2>&1 | head -1
/usr/local/bin/nano --version 2>&1 | head -1
/usr/local/bin/bash -c 'echo bash $BASH_VERSION'
pkginfo NETHACK
echo "STAGE2 DONE"
sync; sync
exit 0
