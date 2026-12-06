Atari System V for the TT030 - ready-to-run card image
=======================================================

What this is
------------
Atari System V Release 4.0 (UniSoft's SVR4 for the TT030, 1991-92) with
the unofficial Service Pack 1 already installed:

  - drivers for today's hardware: the DaynaPORT network device that
    ZuluSCSI and BlueSCSI emulate (WiFi), the NetUSBee (Ethernet and USB:
    sticks, keyboard, mouse), the Lightning VME's USB, the TT's own
    sound and MIDI ports
  - the address, name servers and route from DHCP at boot
  - a kernel that uses all the TT-RAM in the machine, up to 256 MB,
    with a swap file to match
  - for an ATW800/2: the transputer link driver, X11R6.3 with the Xatw
    server, XView, all switched on when the card is found
  - Manx, a web browser with HTTPS (text mode and X11), and its mail
    program
  - bash 5.2, vim 9.2, nano 9.2, GNU tar, gzip, less, grep, make, zlib,
    mtools, rsync, and apkg (the AMIX package client) for more

The card
--------
On a FAT32 card for a ZuluSCSI or BlueSCSI:

  HD0.bin        the system disk, SCSI ID 0 (2 GiB)
  NE4.img        an empty file: it makes the DaynaPORT appear at SCSI ID 4
  zuluscsi.ini   or bluescsi.ini: put your WiFi name and password in
                 (2.4 GHz networks only)

The TT's NVRAM boot preference must be "Atari System V" or none.  With
TOS (or another system) preferred, the root-sector loader passes over the
Unix partition and the TT comes up on the TOS desktop with no hard disk.
Set it from TOS with BOOTCONF.APP (its "TT SVR4" button) or Atari's
SETBOOT.PRG (System V floppy disk 11), then switch the TT off and on.

PiSCSI (RaSCSI), untested so far: attach HD0.bin as a hard disk at
SCSI ID 0 (by type, or rename it HD0.hds), and its DaynaPORT emulation
at any ID; the driver finds a "Dayna" device wherever it is.  The
network is then the Pi's; NE4.img and the .ini files are not used.

First boot
----------
The first boot is like any other: the kernel on the image fits every
TT, so it is not rebuilt for your hardware.  The service pack's drivers
are loadable modules in /etc/conf/mod.d: the DaynaPORT (dp), the
NetUSBee's Ethernet (nu), the ATW800/2's transputer links (tlk) and USB
(ub) load only when their card answers, MIDI (midi) at the first open of
/dev/midi, sound (snd) and the AMIX binaries' system calls (amx) at
boot (/etc/conf/mod_load); `/sbin/modadmin -s` lists what is loaded.  (A Riebl Ethernet card uses the stock driver, which is
linked in: on a TT with one, the second boot rebuilds the kernel once,
which adds a few minutes and prints "/stand/unix is being created".)
Log in as root at the console; root has no password - set one with
`passwd` and add users with `useradd`.

What the boot finds out (/etc/init.d/sp1hw, every boot, one line on
the console and the details in /etc/sp1):
  - memory: the kernel takes the TT-RAM there is (256 MB at most).
    The image comes with a 260 MB swap file, /home/swapfile, for that
    much memory; a machine with 160 MB or less removes it at its first
    boot and has the room on /home instead
  - the network card: the one that reaches a network gets DHCP.  With
    more than one (a NetUSBee and the DaynaPORT, say), each is asked
    for a lease, the NetUSBee first, then the DaynaPORT, then a Riebl
    card, and the first that answers is used; what each said is in
    /etc/sp1/netprobe.  Put nu, dp or la in /etc/inet/sp1net to choose
    the card yourself, or `static` to keep your own network setup
  - an ATW800/2: X11R6.3's Xatw server takes over from the stock X11R4
    one, the T425 is wiped at boot, and tprobe's census of the
    transputers is in /etc/sp1/transputers.  Its screen is 1024x768 in
    256 colours, which every card can show.  `atwconf` (as root)
    changes the mode: a dialog under X, or `atwconf -l` and, say,
    `atwconf -m 800x600 -d 32` from a shell.  Modes the card cannot
    show are greyed out: 24-bit colour at 1024x768 needs its full 4 MB
    (jumpers A0 and A1 closed).  X restarts in the new mode and asks
    whether to keep it; without an answer the mode before comes back
    after 20 seconds (`atwconf -back` does that from a shell too).
    Without the card the
    loader's Riebl probe is put back at its real address from the next
    boot on (the image ships it moved, as the ATW800/2's video memory
    answers there).
The stock kernel objects stay in /stand (KERNEL.stock, PLATFORM.stock,
CLOCK.pre-1968) and the stock kernel itself as /stand/unix.stock: boot
it from the loader's prompt if ever needed.
The system comes up in X (the stock X11R4 server on the TT's screen);
`init 2` from a console login gives a plain text system, and editing
/etc/inittab (is:4: -> is:2:) makes that the default.

X, the console and the window manager
-------------------------------------
With the ATW800/2, X runs on the card and the TT's own screen keeps a
console login.  There is one keyboard: Ctrl+Alt+F10 on the card's X
screen lends it, and the mouse, to the console.  Logging out of the
console, or `atwkbd`, gives it back to X, and so does a minute without
a login.  Without the card, X has the TT's screen as on a stock system.

The window manager is OpenLook (olvwm) unless you pick another: the
"Window manager" button under the login box drops a list of the ones
installed (OpenLook, twm, JWM, Motif's mwm), and your pick is kept for
your next login in ~/.wm.  From a
shell, `setwm` lists them and shows yours, `setwm twm` sets yours,
`setwm -u` forgets it, and root's `setwm -d twm` changes everyone's
default (/etc/X11/wm).  twm's menu is on the left mouse button over the
desktop, JWM's on the left or right one; JWM's taskbar runs along the
top, and OpenLook and twm put their icons there, clear of the panel
along the bottom.  A ~/.xsession of your own replaces all of this.

Motif's mwm on the card gets colours: its stock settings were made for
the TT's black-and-white screen.  Both sets are kept in
/usr/local/lib/sp1/app-defaults (Mwm.colour, and Mwm.mono = the stock
file); as root, `mwmcolour mono` goes back to the stock look and
`mwmcolour colour` to the colours, from the next login (`mwmcolour`
alone says which is in use).  The X server on the TT's own screen is
not affected.

Time
----
The clock is read as TOS sets it (the stock driver was two years
ahead), and at every boot with a network the time is set from
pool.ntp.org (/etc/rc2.d/S99ttntp).  The time zone that comes with the
system is US Eastern, so SET YOUR ZONE in /etc/TIMEZONE first - with
the wrong zone the clock shows the right moment in the wrong place,
hours off your wall clock.  Change the file's TZ= line, as in

    TZ=:US/Mountain

The four US zones, :US/Eastern, :US/Central, :US/Mountain and
:US/Pacific, have today's daylight-time dates (the second Sunday in
March to the first Sunday in November).  Elsewhere give the
standard-zone name, hours west of Greenwich and the daylight name
(GMT0BST, MET-1DST...); ASV's libc then puts daylight time on the 1987
US dates, the first Sunday in April to the last in October.  It counts
from the next boot or login; `date` shows the result, and `ttntp -z`
(with a network) sets the TT's clock chip to the new local time, which
is what TOS shows.  Without a network ttntp is skipped and the
clock stays as TOS set it.

Network: /etc/inet/hosts.net gets the address from DHCP at every boot;
`ifconfig en0` shows it, `netstat -rn` the route.  Without a DHCP server
the static line in hosts.net stays in force.  Without a DaynaPORT the
boot says so ("/dev/en0: No such device", "slink failed") and goes on.
telnet and ftp are open for your own LAN as the stock system had them.
A /core in the root directory after every boot is the stock NFS mountd
crashing at start: harmless, and as it was.

Memory
------
A process may have 16 MB of data and 16 MB of address space by default,
both as hard limits.  The display manager raises both to 128 MB for the
sessions it starts, and /etc/profile does the same at root's logins;
another user's console or telnet login keeps the 16 MB (only root may
raise a hard limit), so run big programs such as xmanx under X.

Manx
----
  manx URL           the text browser (q quits, ? help)
  xmanx URL          the same under X (/usr/bin/X11)
  manxmail           IMAP/SMTP mail, see manxmail -h
  ufetch -o FILE URL fetches a file over HTTP or HTTPS (redirects
                     followed), Manx's network core as a command
HTTPS needs, once per user, a certificate store and a random seed (the
machine has no hardware randomness).  The first https page in manx or
xmanx offers to make both: the store takes about a minute, then you
type random keys until the bar fills.  By hand, `manxtrust roots
/usr/local/share/manx/cacert.pem` and `manxtrust seed` do the same, and
manxmail uses the same ones.  /etc/profile.manx names the CA bundle for
login shells; Manx finds it without that too.

NetUSBee
--------
Ethernet: nu0, the nu module, loaded by the first open of /dev/nu0
when the card answers; `sh /usr/local/lib/netusbee/nuup.sh ADDRESS
NETMASK` brings it up by hand (or `dhcpc -n /dev/nu0` to ask DHCP).  USB: the stack starts on the
card at boot (/etc/default/ub; `ubtool start lightning` moves it to a
Lightning VME); `ubtool devs` lists what it found, `ubtool hid` the
keyboard and mouse.  Without a card the USB driver stays idle and takes
no memory.  A USB stick appears as
/dev/dsk/usb0 (`mdir u:` with mtools).  Power-hungry devices such as a
backlit keyboard need a powered hub: the card feeds them from the
cartridge port.

Tests and tools
---------------
/usr/local/lib/sp1/tests holds the service pack's test programs (sound,
MIDI, the ATW800/2's video and 2D engine, the transputer links) with a
README that says what each one does and touches.  `setboot tos|unix|none`
sets the TT's NVRAM boot preference; `xatwrun -mode 640x480 PROGRAM`
runs one X program full screen on a second Xatw server (ATW800/2).

More software
-------------
  apkg update; apkg search NAME; apkg install NAME
installs AMIX packages from pkg.amigaux.org into /opt/amix.
Packages built for this system (ttycity and vtcity, Micropolis for
terminals, from github.com/slaapliedje/asv-games; NetHack is on the
card already) install with pkgadd after a fetch, as root:
  ufetch -o /tmp/ttycity.pkg https://github.com/slaapliedje/asv-games/releases/download/v3/ttycity-2026.08.23.fd84313.pkg
  pkgadd -d /tmp/ttycity.pkg TTYCITY
`pkgrm TTYCITY` removes it.  ufetch wants the certificate store (Manx
above) for an https address.

Source and notes: github.com/slaapliedje/atari-sysv-sp1 (GPL-2.0).
