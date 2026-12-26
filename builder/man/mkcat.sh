#!/bin/sh
# mkcat.sh - format the manual pages (man1, man4) into cat1, cat4 with
# this PC's nroff, for systems whose ASV has no nroff (the runtime images)
# and so that man need not format a page on a 32 MHz machine. Run it
# after changing a page; the cat pages are committed with the sources.
cd "`dirname "$0"`" || exit 1
for s in 1 4
do	[ -d man$s ] || continue
	mkdir -p cat$s
	rm -f cat$s/*
	for f in man$s/*.$s
	do	[ -f "$f" ] || continue
		n=`basename $f`
		# 80 columns, no bold or underline overstrikes, no hyphenation
		groff -man -Tascii -P-c -rLL=78n -rHY=0 "$f" 2>/tmp/mkcat.err | col -bx > cat$s/$n
		[ -s /tmp/mkcat.err ] && { echo "$f:"; cat /tmp/mkcat.err; }
		[ -s cat$s/$n ] || { echo "$f: nothing came out"; exit 1; }
	done
done
rm -f /tmp/mkcat.err
ls cat1 cat4 2>/dev/null | wc -l
