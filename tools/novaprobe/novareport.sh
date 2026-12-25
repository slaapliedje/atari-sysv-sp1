#!/sbin/sh
# novareport.sh: what Atari System V and Xnova make of a Nova/Mach64 card.
#
#	sh novareport.sh		look only; writes /tmp/novareport.txt
#	sh novareport.sh try		also start Xnova by hand six times for
#					half a minute each (the X login is stopped
#					for the test and started again afterwards)
#	sh novareport.sh mem		look, then measure how much video memory
#					a Mach64 has (four bytes are written in
#					16 places of video memory and put back;
#					best with the X login showing)
#	sh novareport.sh install	put the Xnova beside this script in place
#					of the system's (the old one is kept as
#					Xnova.old) and start the X login again
#
# With an Xnova program beside this script, "try" uses that one and leaves
# the system's alone.
#
# Run it as root from a telnet or ssh login, in the directory it was
# unpacked in (the novaprobe program is beside it). Send back
# /tmp/novareport.txt, and for "try" what the monitor showed in each step.
PATH=/sbin:/usr/sbin:/usr/bin:/usr/ucb:/etc:/usr/x11r6/bin; export PATH
X=/usr/x11r6
O=/tmp/novareport.txt
H=`dirname $0`; H=`cd $H; pwd`
E=$X/lib/X11/xdm/xdm-errors
XN=$X/bin/Xnova
[ -x $H/Xnova ] && XN=$H/Xnova

sec() { echo; echo "==== $*"; }
probe() {	# the card's registers as they are now (read only)
	if [ -x $H/novaprobe ]; then
		(cd /tmp && $H/novaprobe; rm -f /tmp/NOVAROM.BIN)
	else
		echo "novaprobe is not beside this script"
	fi
}

look() {
	sec "novareport 9, `date`"
	uname -a
	sec "the image"
	for f in /etc/opt/sp1/build /etc/opt/sp1/features /etc/asvbuild /etc/asvfeatures
	do	[ -f $f ] && { echo "-- $f:"; head -30 $f; }
	done
	sec "what the boot found (/etc/opt/sp1, older: /etc/sp1)"
	for f in /etc/opt/sp1/atw800 /etc/opt/sp1/nova /etc/sp1/*
	do	[ -f $f ] || continue
		n=`wc -c < $f`
		[ $n -lt 400 ] && { echo "-- $f:"; cat $f; }
	done
	sec "run level and the X login"
	who -r
	egrep '^is:|^xd:|^cx:' /etc/inittab
	ps -ef | egrep 'Xnova|Xatw|xdm|console' | egrep -v egrep
	sec "the X servers"
	ls -l $X/bin/Xnova $X/bin/Xatw 2>&1
	[ $XN != $X/bin/Xnova ] && { ls -l $XN; sum $XN $X/bin/Xnova; }
	sec "Xnova -probe"
	$X/bin/Xnova -probe; echo "exit status $?"
	sec "Xnova -listmodes"
	$X/bin/Xnova -listmodes
	sec "the end of xdm-errors"
	tail -60 $E 2>&1
	sec "every line Xnova wrote there"
	grep 'nova:' $E 2>&1 | tail -40
	sec "the card now (novaprobe)"
	probe
}

try1() {	# try1 LABEL XNOVA-ARGS...
	l=$1; shift
	sec "try $l: Xnova :0 $*"
	echo "step $l: Xnova $* - look at the monitor now" > /dev/tty
	$XN :0 -ac "$@" > /tmp/novatry.log 2>&1 &
	p=$!
	sleep 15
	if kill -0 $p 2> /dev/null; then
		echo "(Xnova is running)"
		# a white screen, then a grey one, so a picture is easy to tell
		$X/bin/xsetroot -display :0 -solid white > /dev/null 2>&1
		sleep 8
		$X/bin/xsetroot -display :0 -solid grey50 > /dev/null 2>&1
		echo "-- the card while Xnova runs:"
		probe
		sleep 8
		kill $p; sleep 4
		kill -0 $p 2> /dev/null && { kill -9 $p; sleep 2; }
	else
		echo "(Xnova had stopped within 15 seconds)"
	fi
	echo "-- what Xnova said:"
	cat /tmp/novatry.log
	rm -f /tmp/novatry.log
}

try() {
	lvl=`who -r | awk '{ print $3 }'`
	sec "try: run level was $lvl"
	if ps -ef | egrep 'Xnova|Xatw|xdm' | egrep -v egrep > /dev/null; then
		echo "stopping the X login (init 3)"
		init 3; sleep 25
		ps -ef | egrep 'Xnova|Xatw|xdm' | egrep -v egrep
	fi
	echo "Xnova used: $XN"
	try1 A -mode 640x480
	try1 B -mode 800x600
	try1 C -mode 1024x768
	# the two changes of round 7, one at a time, to tell which one counts
	try1 D -mode 1024x768 -leave 4
	try1 E -mode 1024x768 -leave 8
	try1 F -mode 1024x768 -leave 3
	if [ "$lvl" = 4 ]; then
		echo "starting the X login again (init 4)"
		init 4
	fi
}

if [ "$1" = install ]; then
	[ -x $H/Xnova ] || { echo "no Xnova beside this script"; exit 1; }
	lvl=`who -r | awk '{ print $3 }'`
	[ "$lvl" = 4 ] && { init 3; sleep 25; }
	[ -f $X/bin/Xnova.old ] || cp $X/bin/Xnova $X/bin/Xnova.old
	cp $H/Xnova $X/bin/Xnova && chmod 755 $X/bin/Xnova || exit 1
	ls -l $X/bin/Xnova $X/bin/Xnova.old
	[ "$lvl" = 4 ] && init 4
	echo "Installed. To go back: cp $X/bin/Xnova.old $X/bin/Xnova"
	exit 0
fi
look > $O 2>&1
if [ "$1" = mem ]; then
	{
	sec "video memory (novaprobe mem)"
	if ps -ef | egrep 'Xnova' | egrep -v egrep > /dev/null
	then	echo "Xnova is running"
	else	echo "Xnova is not running"
	fi
	if [ -x $H/novaprobe ]
	then	$H/novaprobe mem; echo "exit status $?"
	else	echo "novaprobe is not beside this script"
	fi
	} >> $O 2>&1
	sed -n '/^==== video memory/,$p' $O
fi
if [ "$1" = try ]; then
	echo "Six steps of about 40 seconds each (A to F). For each, note what"
	echo "the monitor shows: nothing, 'out of range', a rolling or torn picture,"
	echo "white then grey, or anything else."
	try >> $O 2>&1
fi
echo "Written: $O (`wc -l < $O` lines). Please send that file back."
