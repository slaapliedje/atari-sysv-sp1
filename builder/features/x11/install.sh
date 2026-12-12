# x11: the trees under /home/sp1, linked from /usr; sp1's xdm set-up;
# the ATW800/2 detection at boot and init's xd/cx lines
P=$FEAT/payload
X=/usr/x11r6; OW=/usr/openwin
[ -d /home/sp1 ] || mkdir /home/sp1
chmod 755 /home/sp1
(cd /home/sp1 && cpio -icdum < $P/xtrees.cpio) || exit 1
for d in x11r6 openwin; do
	[ -d /usr/$d ] || ln -s /home/sp1/$d /usr/$d || exit 1
done
ls $X/bin/Xatw $X/bin/xdm $OW/bin/olwm || exit 1
cp $P/Xstartup $X/lib/X11/xdm/Xstartup && chmod 775 $X/lib/X11/xdm/Xstartup || exit 1
cp $P/Xservers $X/lib/X11/xdm/Xservers && chmod 644 $X/lib/X11/xdm/Xservers || exit 1
cp $P/xdm-config $X/lib/X11/xdm/xdm-config && chmod 644 $X/lib/X11/xdm/xdm-config || exit 1
cp $P/atwconf $X/bin/atwconf && chmod 755 $X/bin/atwconf || exit 1
cp $P/ttpanel $X/bin/ttpanel && chmod 755 $X/bin/ttpanel || exit 1
cp $P/Xsetup_0 $X/lib/X11/xdm/Xsetup_0 && chmod 775 $X/lib/X11/xdm/Xsetup_0 || exit 1
cp $P/Xatw $X/bin/Xatw && chmod 755 $X/bin/Xatw || exit 1
if [ -f $P/Xnova ]; then cp $P/Xnova $X/bin/Xnova && chmod 755 $X/bin/Xnova || exit 1; fi
cp $P/atwkbd.sh /usr/bin/atwkbd && chmod 755 /usr/bin/atwkbd || exit 1
cp $P/Xsession $X/lib/X11/xdm/Xsession && chmod 775 $X/lib/X11/xdm/Xsession || exit 1
cp $P/wmchooser $X/lib/X11/xdm/wmchooser && chmod 755 $X/lib/X11/xdm/wmchooser || exit 1
[ -d /etc/X11 ] || mkdir /etc/X11
cp $P/wms /etc/X11/wms && chmod 644 /etc/X11/wms || exit 1
cp $P/default_wm /etc/X11/wm && chmod 644 /etc/X11/wm || exit 1
cp $P/setwm.sh /usr/bin/setwm && chmod 755 /usr/bin/setwm || exit 1
[ -d $X/lib/X11/twm ] || mkdir $X/lib/X11/twm
cp $P/system.twmrc $X/lib/X11/twm/system.twmrc && chmod 644 $X/lib/X11/twm/system.twmrc || exit 1
cp $P/jwm $X/bin/jwm && chmod 755 $X/bin/jwm || exit 1
[ -d $X/lib/X11/jwm ] || mkdir $X/lib/X11/jwm
cp $P/system.jwmrc $X/lib/X11/jwm/system.jwmrc && chmod 644 $X/lib/X11/jwm/system.jwmrc || exit 1
# Motif's mwm: the chooser's entry (stock 1.1.1, or 2.3.8 with the motif
# feature) and its resources, colour or the stock monochrome set
[ -d /usr/local/lib/sp1 ] || mkdir -p /usr/local/lib/sp1
sh $P/mwminstall.sh $P `cat $P/mwm_colour` || exit 1
for f in x11r6/bin/Xatw.acc x11r6/bin/Xatw.new x11r6/bin/Xatw.pre-bib x11r6/bin/Xatw.pre-vt x11r6/bin/Xatw.vt1 \
	 x11r6/bin/ttpanel.old x11r6/bin/ttpanel.old2 x11r6/bin/xterm.dupecho openwin/bin/olvwm.pre-panel openwin/lib/openwin-menu.pre-panel; do
	rm -f /home/sp1/$f
done
find /home/sp1 -type f -perm -0002 -exec chmod o-w {} \;
# the display manager and the console, picked when init starts them
[ -d /usr/local/lib/sp1 ] || mkdir -p /usr/local/lib/sp1
cp $P/xdm.sh /usr/local/lib/sp1/xdm && chmod 755 /usr/local/lib/sp1/xdm || exit 1
cp $P/console.sh /usr/local/lib/sp1/console && chmod 755 /usr/local/lib/sp1/console || exit 1
grep -v '^cx:' /etc/inittab | sed 's|^xd:4:respawn:.*|xd:4:respawn:/usr/local/lib/sp1/xdm|' > /tmp/inittab.new
grep '^xd:4:respawn:/usr/local/lib/sp1/xdm$' /tmp/inittab.new > /dev/null || { echo "inittab: no xd line to replace"; exit 1; }
echo 'cx:4:respawn:/usr/local/lib/sp1/console' >> /tmp/inittab.new
cp /tmp/inittab.new /etc/inittab && chmod 644 /etc/inittab && rm -f /tmp/inittab.new || exit 1
# the card's presence at boot, before xdm: the tlk module loads only where it answers
[ -d /etc/sp1 ] || mkdir /etc/sp1
cat > /etc/init.d/atw <<'EOT'
#!/sbin/sh
# /etc/init.d/atw - is the ATW800/2 there? (asvbuild x11). The tlk module
# loads only where the card's CPLD answers; /etc/sp1/atw800 is read by
# /usr/local/lib/sp1/xdm and console when init starts them. Without it, is
# there a Nova with a Mach64 (Xnova -probe reads its chip id through
# /dev/mem, which refuses an address nothing answers): /etc/sp1/nova.
case "$1" in
start)
	atw=no
	[ -f /etc/conf/mod.d/tlk -a -x /sbin/modadmin ] && { /sbin/modadmin -Q tlk || /sbin/modadmin -l tlk; } > /dev/null 2>&1 && atw=yes
	[ -d /etc/sp1 ] || mkdir /etc/sp1
	echo $atw > /etc/sp1/atw800
	echo "ATW800/2: $atw" > /dev/console
	nova=no
	[ $atw = no -a -x /usr/x11r6/bin/Xnova ] && /usr/x11r6/bin/Xnova -probe > /dev/null 2>&1 && nova=yes
	echo $nova > /etc/sp1/nova
	[ $nova = yes ] && echo "Nova/Mach64: yes" > /dev/console
	;;
esac
exit 0
EOT
chmod 744 /etc/init.d/atw
rm -f /etc/rc2.d/S06atw; ln /etc/init.d/atw /etc/rc2.d/S06atw || exit 1
grep 'xd:\|cx:' /etc/inittab
exit 0
