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
cp $P/Xstartup $X/lib/X11/xdm/Xstartup && chmod 755 $X/lib/X11/xdm/Xstartup || exit 1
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
cp $P/Xreset $X/lib/X11/xdm/Xreset && chmod 755 $X/lib/X11/xdm/Xreset || exit 1
cp $P/Xsetup_0 $X/lib/X11/xdm/Xsetup_0 && chmod 755 $X/lib/X11/xdm/Xsetup_0 || exit 1
# xfuji: Xsetup_0 has it colour the root and turn key repeat on (the copy
# in the X trees knows neither option)
rm -f $X/lib/X11/xdm/xfuji	# (it runs while the login screen is up)
cp $P/xfuji $X/lib/X11/xdm/xfuji && chmod 755 $X/lib/X11/xdm/xfuji || exit 1
cp $P/Xatw $X/bin/Xatw && chmod 755 $X/bin/Xatw || exit 1
if [ -f $P/Xnova ]; then cp $P/Xnova $X/bin/Xnova && chmod 755 $X/bin/Xnova || exit 1; fi
if [ -f $P/Xcd2 ]; then cp $P/Xcd2 $X/bin/Xcd2 && chmod 755 $X/bin/Xcd2 || exit 1; fi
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
cp $P/Xsession $X/lib/X11/xdm/Xsession && chmod 755 $X/lib/X11/xdm/Xsession || exit 1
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
# other packages' lines (CDE's dtwm) are kept over a re-install (nawk: the
# system's awk is the old one, without FNR and "in")
rm -f /tmp/wms.keep
[ -f /etc/X11/wms ] && nawk 'NR == FNR { if ($1 !~ /^#/) have[$1] = 1; next } $1 !~ /^#/ && NF && !($1 in have)' $P/wms /etc/X11/wms > /tmp/wms.keep
cp $P/wms /etc/X11/wms && chmod 644 /etc/X11/wms || exit 1
[ -s /tmp/wms.keep ] && cat /tmp/wms.keep >> /etc/X11/wms
rm -f /tmp/wms.keep
cp $P/default_wm /etc/X11/wm && chmod 644 /etc/X11/wm || exit 1
cp $P/setwm.sh /opt/sp1/bin/setwm && chmod 755 /opt/sp1/bin/setwm || exit 1
[ -d $X/lib/X11/twm ] || mkdir $X/lib/X11/twm
cp $P/system.twmrc $X/lib/X11/twm/system.twmrc && chmod 644 $X/lib/X11/twm/system.twmrc || exit 1
# the stock template gives every new user a .twmrc of their own, which hides
# that menu (Applications, Log out...): keep it, but out of /etc/skel
[ -f /etc/skel/.twmrc ] && { [ -d /opt/sp1/lib ] || mkdir -p /opt/sp1/lib; mv /etc/skel/.twmrc /opt/sp1/lib/twmrc.stock || exit 1; }
cp $P/jwm $X/bin/jwm && chmod 755 $X/bin/jwm || exit 1
[ -d $X/lib/X11/jwm ] || mkdir $X/lib/X11/jwm
cp $P/system.jwmrc $X/lib/X11/jwm/system.jwmrc && chmod 644 $X/lib/X11/jwm/system.jwmrc || exit 1
# OpenLook's menu: "Log out..." (the dialog: log out, restart, shut down)
# above its own Exit
M=/usr/openwin/lib/openwin-menu
if [ -f $M ] && grep ttlogout $M > /dev/null; then :
elif [ -f $M ]; then
	sed 's|^"Exit"[ 	][ 	]*EXIT|"Log out..."	exec /usr/x11r6/bin/ttlogout\
&|' $M > /tmp/owmenu.$$ && grep ttlogout /tmp/owmenu.$$ > /dev/null && cp /tmp/owmenu.$$ $M
	rm -f /tmp/owmenu.$$
fi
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
# With neither, a Crazy Dots II (Xcd2 -probe, the same way):
# /etc/opt/sp1/cd2.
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
	cd2=no
	[ $atw = no -a $nova = no -a -x /usr/x11r6/bin/Xcd2 ] && /usr/x11r6/bin/Xcd2 -probe > /dev/null 2>&1 && cd2=yes
	echo $cd2 > /etc/opt/sp1/cd2
	[ $cd2 = yes ] && echo "Crazy Dots II: yes" > /dev/console
	;;
esac
exit 0
EOT
chmod 744 /etc/init.d/atw
rm -f /etc/rc2.d/S06atw; ln /etc/init.d/atw /etc/rc2.d/S06atw || exit 1
# xquiet: at shutdown, end the programs before the network goes (rc0 and
# rc6 both run /etc/rc0.d)
cat > /etc/init.d/xquiet <<'EOT'
#!/sbin/sh
# /etc/init.d/xquiet (K67xquiet in rc0.d): end the programs that are still
# running before the network is taken down (K69inet).
#
# Every X program here talks to the X server over TCP.  One that is still
# running when K69inet unlinks the network (slink -u) cannot finish: it
# hangs in its exit with its files open, kill -9 does not end it, and the
# disk its program is on stays in use.  CDE's window manager did that at
# every shutdown from inside a session, and the next boot then checked all
# of /opt, for minutes.  rc0 kills everything anyway, but only after the K
# scripts; this does it first, and politely: SIGTERM, up to 15 seconds for
# the programs to save and go, then SIGKILL for what is left.
case "$1" in
stop)
	/usr/sbin/killall 15
	n0=0; i=0
	while [ $i -lt 15 ]
	do
		/usr/bin/sleep 1
		n=`/usr/bin/ps -e | /usr/bin/wc -l`
		# the same count twice: nothing more is leaving
		[ "$n" -eq "$n0" ] && break
		n0=$n; i=`/usr/bin/expr $i + 1`
	done
	/usr/sbin/killall 9
	/usr/bin/sleep 1
	;;
esac
exit 0
EOT
chmod 744 /etc/init.d/xquiet
rm -f /etc/rc0.d/K67xquiet; ln /etc/init.d/xquiet /etc/rc0.d/K67xquiet || exit 1
egrep 'xd:|cx:' /etc/inittab
exit 0
