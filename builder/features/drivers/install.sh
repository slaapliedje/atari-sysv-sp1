# drivers: the loader and ub's empty rows linked into the kernel here (one
# buildsys, so the next boot needs no relink), every module where the
# loader looks, their majors registered at every boot (S02dlm), and the
# device nodes.  A module loads at the first open of its device, and only
# where its card answers.
cd $FEAT/payload || exit 1
# the loader: /boot/DLM, the spare rows, mkksym and modadmin (the relink
# comes with ub's buildsys below)
(cd dlm && chmod 755 mkksym modadmin && DLM_NOBUILD=1 sh ./install.sh) || exit 1
cp dlm/dlm.init /etc/init.d/dlm && chmod 744 /etc/init.d/dlm || exit 1
rm -f /etc/rc2.d/S02dlm; ln /etc/init.d/dlm /etc/rc2.d/S02dlm || exit 1
[ -d /etc/conf/mod.d ] || mkdir -p /etc/conf/mod.d
[ -f /etc/conf/mod_register ] || echo '# TYPE NAME MAJOR (sdev = STREAMS driver, cdev = character driver)' > /etc/conf/mod_register
[ -f /etc/conf/mod_load ] || echo '# modules loaded at boot, one a line' > /etc/conf/mod_load
# ide, acsi: their empty drivers (the rows the modules fill) go into the
# kernel with the same buildsys
# (not over the full drivers that "boot from ACSI/IDE" built in: /sbin/rootdisk
# is its mark, and without them the root disk would not be found)
DISKS="ide acsi"; [ -f /sbin/rootdisk ] && DISKS=
for n in $DISKS
do	N=`echo $n | tr '[a-z]' '[A-Z]'`
	cp $n/master.d-$n /etc/master.d/$n || exit 1
	(cd $n && /usr/sbin/mkboot -m /etc/master.d -d /boot $n.o) || exit 1
	grep "^INCLUDE:$N\$" /stand/system > /dev/null || echo "INCLUDE:$N" >> /stand/system
done
# ub: the device nodes, ubtool, /etc/init.d/ub (it loads the module and
# starts the daemon where a host controller answers), /etc/opt/sp1/ub, and
# the empty driver into the kernel: buildsys relinks it now, the loader too
[ -f /etc/default/ub -a ! -f /etc/opt/sp1/ub ] && mv /etc/default/ub /etc/opt/sp1/ub
rm -f /usr/bin/ubtool
(cd ub && UB_BIN=/opt/sp1/bin UB_CONF=/etc/opt/sp1/ub sh ./install.sh) || exit 1
grep '^INCLUDE:UB$' /stand/system > /dev/null || { echo "no INCLUDE:UB"; exit 1; }
grep '^INCLUDE:DLM$' /stand/system > /dev/null || { echo "no INCLUDE:DLM"; exit 1; }
bus=`cat usb_bus`
sed "s/^BUS=.*/BUS=$bus/" /etc/opt/sp1/ub > /tmp/ub.default && cp /tmp/ub.default /etc/opt/sp1/ub || exit 1
rm -f /tmp/ub.default
# the modules
for m in dp nu md tlk ub snd midi ide acsi ktt
do
	cp mod.d/$m /etc/conf/mod.d/$m && chmod 644 /etc/conf/mod.d/$m || exit 1
done
for r in "sdev dp 41" "sdev nu 45" "sdev md 47" "cdev tlk 42" "cdev snd 43" "cdev midi 44"
do
	set -- $r
	grep "^$1 $2 " /etc/conf/mod_register > /dev/null || echo "$r" >> /etc/conf/mod_register
done
grep '^snd$' /etc/conf/mod_load > /dev/null || echo snd >> /etc/conf/mod_load
[ -f /etc/conf/mod_try ] || echo '# modules tried at boot, one a line: in only where their hardware answers' > /etc/conf/mod_try
for m in $DISKS
do	grep "^$m\$" /etc/conf/mod_try > /dev/null || echo $m >> /etc/conf/mod_try
done
chmod 644 /etc/conf/mod_register /etc/conf/mod_load /etc/conf/mod_try
# ktt: the kernel's code in TT-RAM, loaded by the last boot script (it
# refuses, and changes nothing, where the copy would not be in TT-RAM)
cp ktt.init /etc/init.d/ktt && chmod 744 /etc/init.d/ktt || exit 1
rm -f /etc/rc2.d/S99ktt; ln /etc/init.d/ktt /etc/rc2.d/S99ktt || exit 1
echo "KTT=`cat kernel_ttram`" > /etc/opt/sp1/ktt && chmod 644 /etc/opt/sp1/ktt || exit 1
rm -f /etc/default/ktt
cat /etc/opt/sp1/ktt
# the device nodes: dp0 the DaynaPORT's (c 63 41; it was en0 until patcher
# 1.8, which a Riebl could then not have), en0 the Riebl's (the stock la
# driver, c 63 5), nu0 the NetUSBee's, md0 a SidecarTridge's WiFi (MD/Net)
rm -f /dev/en0 /dev/dp0 /dev/nu0 /dev/md0
mknod /dev/dp0 c 63 41 && chmod 644 /dev/dp0 || exit 1
mknod /dev/en0 c 63 5 && chmod 644 /dev/en0 || exit 1
mknod /dev/nu0 c 63 45 && chmod 600 /dev/nu0 || exit 1
mknod /dev/md0 c 63 47 && chmod 600 /dev/md0 || exit 1
# A card in the VME slot and the stock Riebl (Lance) driver.  The memory of
# an ATW800/2 or a Nova answers at the Riebl's address, 0xFEC10000, and the
# stock driver then hangs the boot, so the image ships the loader's probe
# for it parked at 0x00D0FFF0, where a TT has nothing (past the most
# ST-RAM, 10 MB, and below the ROM).  /etc/init.d/vmecard looks at every
# boot: with a graphics card it stays parked, with none it goes back, so a
# Riebl is found from the next boot on.  (Until patcher 1.8 this was part
# of x11, and an image without X hung with such a card.)
[ -d /etc/opt/sp1/boot ] || mkdir -p /etc/opt/sp1/boot
cp vmeok /etc/opt/sp1/boot/vmeok && chmod 755 /etc/opt/sp1/boot/vmeok || exit 1
cat > /etc/init.d/vmecard <<'EOT'
#!/sbin/sh
# rc2 runs every S script again at each change between run levels 2, 3
# and 4 (init 3, init 4).  From /etc/rc2.d this one acts only at boot
# (the state before, last in "who -r", is S or 1); by hand it always runs.
case "$0" in */rc2.d/*) case "`/sbin/who -r`" in *S|*1|*"S "|*"1 ") ;; *) exit 0 ;; esac ;; esac
# /etc/init.d/vmecard - is a graphics card in the VME slot? (asvbuild
# drivers).  An ATW800/2 where the tlk module loads (its CPLD answers) or
# its memory answers; a Nova or CrazyDots where its VGA register 3C3
# answers (Mach32/Mach64 at FE900000, ET4000 at FEDC0000, CrazyDots at
# FEBF0000).  Not while asvbuild is still building the image: that runs
# in an emulator without the cards.
case "$1" in
start)
	card=no
	[ -f /etc/conf/mod.d/tlk -a -x /sbin/modadmin ] && { /sbin/modadmin -Q tlk || /sbin/modadmin -l tlk; } > /dev/null 2>&1 && card=yes
	V=/etc/opt/sp1/boot/vmeok
	if [ $card = no -a -x $V ]; then
		for a in FE9003C3 FEDC03C3 FEBF03C3
		do	$V $a 2> /dev/null && { card=yes; break; }
		done
	fi
	echo $card > /etc/opt/sp1/vmecard
	if [ $card = yes ]; then
		[ -f /stand/edt_data.atw ] && { cmp -s /stand/edt_data.atw /stand/edt_data || cp /stand/edt_data.atw /stand/edt_data; }
	elif [ -f /stand/edt_data.la ] && grep "asvbuild's hook" /etc/rc2.d/S75rpc > /dev/null 2>&1; then
		:
	elif [ -f /stand/edt_data.la ]; then
		cmp -s /stand/edt_data.la /stand/edt_data || {
			cp /stand/edt_data.la /stand/edt_data
			echo "no graphics card in the VME slot: a Riebl Ethernet card is looked for from the next boot on" > /dev/console; }
	fi
	;;
esac
exit 0
EOT
chmod 744 /etc/init.d/vmecard
rm -f /etc/rc2.d/S05vmecard; ln /etc/init.d/vmecard /etc/rc2.d/S05vmecard || exit 1
# the two device tables it chooses from, and the parked one in place: the
# first boot on a TT with such a card must not probe for a Riebl
if grep 0xfec0fff0 /stand/edt_data > /dev/null; then
	cp /stand/edt_data /stand/edt_data.la || exit 1
	sed 's/0xfec0fff0/0x00d0fff0/; s/0xfec10000/0x00d10000/' /stand/edt_data.la > /stand/edt_data.atw
	grep 0x00d0fff0 /stand/edt_data.atw > /dev/null || { echo "edt_data: the Riebl probe row was not moved"; exit 1; }
	cp /stand/edt_data.atw /stand/edt_data || exit 1
	grep '^LA' /stand/edt_data
elif [ ! -f /stand/edt_data.la ]; then
	echo "edt_data: no Riebl probe row at 0xfec0fff0, left alone"
fi
# the drivers' status tools, in /opt/sp1/bin (an older patcher: /usr/local/bin)
B=/opt/sp1/bin
rm -f /usr/local/bin/mdstat /usr/local/bin/idestat /usr/local/bin/acsistat
cp mdstat $B/mdstat && chmod 755 $B/mdstat || exit 1
# IDE disks: master 0 and slave 1, slices 0-f as on the SCSI disks
# (minor unit * 16 + slice), block and raw
for u in 0 1
do	n=0
	for s in 0 1 2 3 4 5 6 7 8 9 a b c d e f
	do	m=`expr $u \* 16 + $n`; n=`expr $n + 1`
		rm -f /dev/dsk/ide${u}s$s /dev/rdsk/ide${u}s$s
		mknod /dev/dsk/ide${u}s$s b 48 $m && mknod /dev/rdsk/ide${u}s$s c 48 $m || exit 1
		chmod 600 /dev/dsk/ide${u}s$s /dev/rdsk/ide${u}s$s
	done
done
cp idestat $B/idestat && chmod 755 $B/idestat || exit 1
# ACSI disks: targets 0-7, slices 0-f (minor target * 16 + slice)
for u in 0 1 2 3 4 5 6 7
do	n=0
	for s in 0 1 2 3 4 5 6 7 8 9 a b c d e f
	do	m=`expr $u \* 16 + $n`; n=`expr $n + 1`
		rm -f /dev/dsk/acsi${u}s$s /dev/rdsk/acsi${u}s$s
		mknod /dev/dsk/acsi${u}s$s b 49 $m && mknod /dev/rdsk/acsi${u}s$s c 49 $m || exit 1
		chmod 600 /dev/dsk/acsi${u}s$s /dev/rdsk/acsi${u}s$s
	done
done
cp acsistat $B/acsistat && chmod 755 $B/acsistat || exit 1
# the links: root and group tlk only (a transputer after a reset answers
# with whatever was left in its memory)
grep '^tlk:' /etc/group > /dev/null || /usr/sbin/groupadd -g 110 tlk || exit 1
rm -f /dev/link0 /dev/link1
mknod /dev/link0 c 42 0 && mknod /dev/link1 c 42 1 || exit 1
chgrp tlk /dev/link0 /dev/link1 && chmod 660 /dev/link0 /dev/link1 || exit 1
# sound and MIDI: anyone may play
rm -f /dev/audio /dev/midi /dev/midit
mknod /dev/audio c 43 0 && mknod /dev/midi c 44 0 && mknod /dev/midit c 44 1 || exit 1
chmod 666 /dev/audio /dev/midi /dev/midit || exit 1
# the NetUSBee's Ethernet by hand: nuup.sh ADDR [NETMASK]
N=/etc/opt/sp1/netusbee
[ -d $N ] || mkdir $N || exit 1
cp nuup.sh strcf.nu $N/ || exit 1
chmod 755 $N/nuup.sh && chmod 644 $N/strcf.nu
rm -rf /usr/local/lib/netusbee
ls -l /etc/conf/mod.d; cat /etc/conf/mod_register /etc/conf/mod_load
ls -l /dev/en0 /dev/dp0 /dev/nu0 /dev/md0 /dev/link0 /dev/link1 /dev/audio /dev/midi /dev/midit /dev/ub0
ls -l /dev/dsk/ide0sf /dev/rdsk/ide1s0 /boot/IDE /dev/dsk/acsi0sf /dev/rdsk/acsi7s0 /boot/ACSI
grep INCLUDE /stand/system
# the new kernel boots next (the modules' features need it running)
touch $STATE/reboot
exit 0
