# x11: the trees in /opt (/opt/X11R6, /opt/openwin), linked from /usr
# (/usr/x11r6, /usr/openwin);
# sp1's xdm set-up; the ATW800/2 detection at boot and init's xd/cx lines
P=$FEAT/payload
X=/usr/x11r6; OW=/usr/openwin
[ -d /opt ] || mkdir /opt
# the trees an older patcher put under /home/sp1 move over
for m in x11r6:X11R6 openwin:openwin; do
	o=/home/sp1/`echo $m | sed 's/:.*//'`; n=/opt/`echo $m | sed 's/.*://'`
	if [ -d $o -a ! -d $n ]; then
		echo "x11: moving $o to $n"
		mkdir $n || exit 1
		(cd $o && find . -depth -print | cpio -pdm $n) || exit 1
		rm -rf $o
	fi
done
[ -d /opt/X11R6 ] || mkdir /opt/X11R6 || exit 1
# the archive says x11r6: unpacked through a link of that name
rm -f /opt/x11r6; ln -s X11R6 /opt/x11r6 || exit 1
if [ -f $P/xtrees.cpio ]; then
	(cd /opt && cpio -icdum < $P/xtrees.cpio) || exit 1
elif [ ! -x /opt/X11R6/bin/xdm -o ! -d /opt/openwin/bin ]; then
	# (a live update keeps the system's trees: they must be there)
	echo "x11: the X trees are not in /opt/X11R6 and /opt/openwin" >&2; exit 1
fi
rm -f /opt/x11r6
chmod 755 /opt/X11R6 /opt/openwin
# /usr/x11r6 is the name the programs were built with (their library path
# and resource files).  /usr/X11R6 is not ours to take: the AMIX X11R6.3
# package (Motif and CDE need it) installs that name as its own link to
# /opt/amix/X11R6, and pkgadd stops when it finds it pointing elsewhere.
for l in x11r6:X11R6 openwin:openwin; do
	u=/usr/`echo $l | sed 's/:.*//'`; t=/opt/`echo $l | sed 's/.*://'`
	[ -h $u ] && rm -f $u
	[ -d $u ] || ln -s $t $u || exit 1
done
ls $X/bin/Xatw $X/bin/xdm $OW/bin/olwm || exit 1
cp $P/Xstartup $X/lib/X11/xdm/Xstartup && chmod 775 $X/lib/X11/xdm/Xstartup || exit 1
cp $P/Xservers $X/lib/X11/xdm/Xservers && chmod 644 $X/lib/X11/xdm/Xservers || exit 1
cp $P/xdm-config $X/lib/X11/xdm/xdm-config && chmod 644 $X/lib/X11/xdm/xdm-config || exit 1
# remote logins (x11 remote_login=yes): who may ask
if [ -f $P/Xaccess ]; then
	cp $P/Xaccess $X/lib/X11/xdm/Xaccess && chmod 644 $X/lib/X11/xdm/Xaccess || exit 1
else
	echo "# no XDMCP (DisplayManager.requestPort is 0)" > $X/lib/X11/xdm/Xaccess
fi
cp $P/atwconf $X/bin/atwconf && chmod 755 $X/bin/atwconf || exit 1
cp $P/ttpanel $X/bin/ttpanel && chmod 755 $X/bin/ttpanel || exit 1
cp $P/ttlogout $X/bin/ttlogout && chmod 755 $X/bin/ttlogout || exit 1
cp $P/Xreset $X/lib/X11/xdm/Xreset && chmod 775 $X/lib/X11/xdm/Xreset || exit 1
cp $P/Xsetup_0 $X/lib/X11/xdm/Xsetup_0 && chmod 775 $X/lib/X11/xdm/Xsetup_0 || exit 1
cp $P/Xatw $X/bin/Xatw && chmod 755 $X/bin/Xatw || exit 1
if [ -f $P/Xnova ]; then cp $P/Xnova $X/bin/Xnova && chmod 755 $X/bin/Xnova || exit 1; fi
# usbconf: USB in a window, in the panel's System drawer
if [ -f $P/usbconf ]; then
	cp $P/usbconf $X/bin/usbconf && chmod 755 $X/bin/usbconf || exit 1
	[ -d /etc/X11/ttpanel.d ] || mkdir -p /etc/X11/ttpanel.d
	chmod 755 /etc/X11 /etc/X11/ttpanel.d
	cat > /etc/X11/ttpanel.d/system.usb <<'EOT'
= System : screen
USB : joystick : usbconf
EOT
	chmod 644 /etc/X11/ttpanel.d/system.usb
fi
# xmatrix: the screen saver; /etc/X11/saver says which (matrix or blank)
if [ -f $P/xmatrix ]; then
	cp $P/xmatrix $X/bin/xmatrix && chmod 755 $X/bin/xmatrix || exit 1
fi
[ -d /etc/X11 ] || mkdir -p /etc/X11
cp $P/saver /etc/X11/saver && chmod 644 /etc/X11/saver || exit 1
rm -f /usr/bin/atwkbd /usr/bin/setwm /usr/bin/mwmcolour
cp $P/atwkbd.sh /opt/sp1/bin/atwkbd && chmod 755 /opt/sp1/bin/atwkbd || exit 1
cp $P/Xsession $X/lib/X11/xdm/Xsession && chmod 775 $X/lib/X11/xdm/Xsession || exit 1
cp $P/wmchooser $X/lib/X11/xdm/wmchooser && chmod 755 $X/lib/X11/xdm/wmchooser || exit 1
[ -d /etc/X11 ] || mkdir /etc/X11
# the panel's buttons for everyone, and the model for a ~/.ttpanelrc
if [ ! -f /etc/X11/ttpanelrc ]; then
	cat > /etc/X11/ttpanelrc <<'EOT'
# /etc/X11/ttpanelrc - the front panel's buttons, for every user who has
# no ~/.ttpanelrc.  For buttons of your own: cp /etc/X11/ttpanelrc
# ~/.ttpanelrc and change that (or use the panel's right-button menu:
# Add, Edit, Remove, which write ~/.ttpanelrc for you), then Reload in
# that menu.
#
#   Label : icon : command
#
# icon: term files edit calc book load game joystick clock mail paint
# tool screen.  A button whose program is not installed is not shown.
# "drawer NAME" makes a drawer; lines starting with ">" after it are its
# buttons, and packages add theirs in /etc/X11/ttpanel.d.
Terminal : term  : xterm
Files    : files : wish
Editor   : edit  : textedit
Calc     : calc  : xcalc
Manuals  : book  : xman
Load     : load  : xload
Screen   : screen : atwconf
Games    : joystick : drawer games
EOT
	chmod 644 /etc/X11/ttpanelrc
fi
# packages put their panel drawer entries here (ttpanel reads it)
[ -d /etc/X11/ttpanel.d ] || mkdir /etc/X11/ttpanel.d
chmod 755 /etc/X11/ttpanel.d
cp $P/wms /etc/X11/wms && chmod 644 /etc/X11/wms || exit 1
cp $P/default_wm /etc/X11/wm && chmod 644 /etc/X11/wm || exit 1
cp $P/setwm.sh /opt/sp1/bin/setwm && chmod 755 /opt/sp1/bin/setwm || exit 1
[ -d $X/lib/X11/twm ] || mkdir $X/lib/X11/twm
cp $P/system.twmrc $X/lib/X11/twm/system.twmrc && chmod 644 $X/lib/X11/twm/system.twmrc || exit 1
# the stock template gives every new user a .twmrc of their own, which hides
# that menu (Applications, Log out...): keep it, but out of /etc/skel
[ -f /etc/skel/.twmrc ] && { mkdir -p /opt/sp1/lib; mv /etc/skel/.twmrc /opt/sp1/lib/twmrc.stock || exit 1; }
cp $P/jwm $X/bin/jwm && chmod 755 $X/bin/jwm || exit 1
[ -d $X/lib/X11/jwm ] || mkdir $X/lib/X11/jwm
cp $P/system.jwmrc $X/lib/X11/jwm/system.jwmrc && chmod 644 $X/lib/X11/jwm/system.jwmrc || exit 1
# Motif's mwm: the chooser's entry (stock 1.1.1, or 2.3.8 with the motif
# feature) and its resources, colour or the stock monochrome set
sh $P/mwminstall.sh $P `cat $P/mwm_colour` || exit 1
for f in x11r6/bin/Xatw.acc x11r6/bin/Xatw.new x11r6/bin/Xatw.pre-bib x11r6/bin/Xatw.pre-vt x11r6/bin/Xatw.vt1 \
	 x11r6/bin/ttpanel.old x11r6/bin/ttpanel.old2 x11r6/bin/xterm.dupecho openwin/bin/olvwm.pre-panel openwin/lib/openwin-menu.pre-panel; do
	rm -f /usr/$f
done
find /opt/X11R6 /opt/openwin -type f -perm -0002 -exec chmod o-w {} \;
rmdir /home/sp1 2>/dev/null
# the display manager and the console, picked when init starts them: in
# /etc/opt/sp1/boot, on the root filesystem (init needs them whether or
# not /opt is mounted).  An older patcher's /usr/local/lib/sp1 goes
B=/etc/opt/sp1/boot
cp $P/xdm.sh $B/xdm && chmod 755 $B/xdm || exit 1
cp $P/console.sh $B/console && chmod 755 $B/console || exit 1
rm -rf /usr/local/lib/sp1
grep -v '^cx:' /etc/inittab | sed "s|^xd:4:respawn:.*|xd:4:respawn:$B/xdm|" > /tmp/inittab.new
grep "^xd:4:respawn:$B/xdm\$" /tmp/inittab.new > /dev/null || { echo "inittab: no xd line to replace"; exit 1; }
echo "cx:4:respawn:$B/console" >> /tmp/inittab.new
cp /tmp/inittab.new /etc/inittab && chmod 644 /etc/inittab && rm -f /tmp/inittab.new || exit 1
# the card's presence at boot, before xdm: the tlk module loads only where it answers
rm -f /etc/sp1/atw800 /etc/sp1/nova; rmdir /etc/sp1 2>/dev/null
cat > /etc/init.d/atw <<'EOT'
#!/sbin/sh
# rc2 runs every S script again at each change between run levels 2, 3
# and 4 (init 3, init 4).  From /etc/rc2.d this one acts only at boot
# (the state before, last in "who -r", is S or 1); by hand it always runs.
case "$0" in */rc2.d/*) case "`/sbin/who -r`" in *S|*1|*"S "|*"1 ") ;; *) exit 0 ;; esac ;; esac
# /etc/init.d/atw - is the ATW800/2 there? (asvbuild x11). The tlk module
# loads only where the card's CPLD answers; /etc/opt/sp1/atw800 is read by
# /etc/opt/sp1/boot/xdm and console when init starts them. Without it, is
# there a Nova with a Mach64 (Xnova -probe reads its chip id through
# /dev/mem, which refuses an address nothing answers): /etc/opt/sp1/nova.
case "$1" in
start)
	atw=no
	[ -f /etc/conf/mod.d/tlk -a -x /sbin/modadmin ] && { /sbin/modadmin -Q tlk || /sbin/modadmin -l tlk; } > /dev/null 2>&1 && atw=yes
	echo $atw > /etc/opt/sp1/atw800
	echo "ATW800/2: $atw" > /dev/console
	nova=no
	[ $atw = no -a -x /usr/x11r6/bin/Xnova ] && /usr/x11r6/bin/Xnova -probe > /dev/null 2>&1 && nova=yes
	echo $nova > /etc/opt/sp1/nova
	[ $nova = yes ] && echo "Nova/Mach64: yes" > /dev/console
	# The loader's Riebl (Lance) probe.  Either card's memory answers at
	# the Riebl's address, 0xFEC10000, and the stock driver then hangs the
	# boot, so the image ships the probe parked at 0x00D0FFF0, where a TT
	# has nothing (past the most ST-RAM, 10 MB, and below the ROM).  With
	# neither card it goes back, so a Riebl is found from the next boot
	# on.  Not while asvbuild is still building the image: that runs in an
	# emulator without the cards.
	if [ $atw = yes -o $nova = yes ]; then
		[ -f /stand/edt_data.atw ] && { cmp -s /stand/edt_data.atw /stand/edt_data || cp /stand/edt_data.atw /stand/edt_data; }
	elif [ -f /stand/edt_data.la ] && grep "asvbuild's hook" /etc/rc2.d/S75rpc > /dev/null 2>&1; then
		:
	elif [ -f /stand/edt_data.la ]; then
		cmp -s /stand/edt_data.la /stand/edt_data || {
			cp /stand/edt_data.la /stand/edt_data
			echo "no ATW800/2 or Nova: a Riebl Ethernet card is looked for from the next boot on" > /dev/console; }
	fi
	;;
esac
exit 0
EOT
chmod 744 /etc/init.d/atw
# the two device tables /etc/init.d/atw chooses from, and the parked one in
# place: the first boot on a TT with the card must not probe for a Riebl
if grep 0xfec0fff0 /stand/edt_data > /dev/null; then
	cp /stand/edt_data /stand/edt_data.la || exit 1
	sed 's/0xfec0fff0/0x00d0fff0/; s/0xfec10000/0x00d10000/' /stand/edt_data.la > /stand/edt_data.atw
	grep 0x00d0fff0 /stand/edt_data.atw > /dev/null || { echo "edt_data: the Riebl probe row was not moved"; exit 1; }
	cp /stand/edt_data.atw /stand/edt_data || exit 1
	grep '^LA' /stand/edt_data
elif [ ! -f /stand/edt_data.la ]; then
	echo "edt_data: no Riebl probe row at 0xfec0fff0, left alone"
fi
rm -f /etc/rc2.d/S06atw; ln /etc/init.d/atw /etc/rc2.d/S06atw || exit 1
grep 'xd:\|cx:' /etc/inittab
exit 0
