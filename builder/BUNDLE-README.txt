ASV patcher
===========

Makes an Atari System V disk image for a TT030 (a real one, the MiSTer TT
core, or Hatari) from a stock ASV image plus the extras you pick: all of
the TT-RAM, the loadable drivers (network cards, USB, transputer links),
networking with DHCP, X11R6.3 on the ATW800/2 graphics card (modern 16:9
and 16:10 screen sizes included), SSH, AMIX programs, Motif and CDE.

Nothing is compiled or installed on your computer. The ASV programs come
prebuilt in this bundle, and the patcher installs them by running ASV
itself in the bundled Hatari, out of sight.


What you need
-------------
1. Your own TOS 3.06 ROM image (TT TOS), e.g. tos306us.img. It isn't
   included because it's Atari's.

2. A stock ASV disk image to start from. The 1.1-06 images at
     http://osarchive.ftp.sh/os/asv/diskimages/  (http only)
   work: asv-vanilla-runtime.img.lz is the smallest. The patcher reads the
   .lz file directly (a .tar.lz too: it takes the disk image out of it),
   and it never changes the image you start from; it always writes a new
   one.

3. An internet connection, if you pick AMIX programs or anything that
   needs them (SSH, apkg, Motif, CDE). AMIX's libraries are Commodore's, so
   they aren't included. The patcher downloads AMIX 2.1's core package from
   pkg.amigaux.org once (11 MB), checks it, and keeps it for later builds.

Nothing else: the patcher carries its own Python and Qt.


Making an image
---------------
1. Unzip this bundle anywhere.
     Windows: right-click the zip and choose "Extract All...". Do not start
              the patcher from inside the zip: double-clicking a zip only
              shows its contents, and a program run from there is copied
              out alone, without the folders it needs.

2. Start the patcher:
     Windows (10 version 1809 or later, or 11):
     double-click "ASV Patcher.exe". If SmartScreen says "Windows
              protected your PC", click "More info", then "Run anyway".
     Mac:     macOS blocks programs downloaded from the web that Apple
              hasn't notarised ("Apple could not verify ..."). Before the
              first start, open Terminal and clear the download flag on the
              whole unzipped folder (type the start, then drag the folder
              onto the Terminal window to fill in its path):
                  xattr -dr com.apple.quarantine ~/Downloads/asv-patcher-DATE
              (DATE being this bundle's date, as in the folder's name.)
              Then double-click "ASV Patcher".
              Run xattr BEFORE opening anything. Once macOS has blocked
              the program, it protects it and xattr may answer "Operation
              not permitted"; then delete the unzipped folder, unzip the
              download again, and run xattr on the fresh folder first.
     Linux:   double-click "ASV Patcher", or run ./"ASV Patcher".

3. In the window:
     - Base image: the stock ASV image (.img or .img.lz) from osarchive,
       or an image this patcher built. Not sp1's ready-made card image
       (HD0.bin): that is a finished system with an older kernel, and the
       patcher stops with a message if it is given one.
     - Write to: "a disk image file", or "an SD card for a ZuluSCSI" or
       "for a BlueSCSI". With an SD card, pick the card itself (or a folder
       to copy onto it) and type your WiFi network and password; the
       patcher puts everything the adapter needs on it (see below).
     - New image: where to write yours, e.g. asv-mytt.img.
     - TOS ROM: your TOS 3.06 image.
     - Tick the features you want. Anything a feature needs is ticked
       for you and greyed out. Click a feature to see what it does and to
       set its options, such as screen size, window manager, network card
       or TT-RAM size.
       The window remembers your picks in asv-patcher.ini, a text file in
       this folder. Nothing is kept in the Windows registry; delete the
       file to start afresh. Passwords are never saved.

4. Click Build. The bar, the clock and the log show each step as it runs.
   Hatari boots ASV in the background, installs your picks, and shuts ASV
   down cleanly. Depending on your computer this takes a few minutes; with
   Motif and CDE ticked, which download about 75 MB inside ASV, up to 40.
   When the status line says "Done", your image is ready.
   To watch ASV at work, set "Hatari's screen" to "in a window" before you
   click Build: its console names each step and its status bar shows the
   disk light. Stop ends the build and the Hatari under it.

   Every image records what it was given in /etc/opt/sp1/features (feature,
   version, patcher, date), so a later patcher can tell what is installed.

The window shows the matching command line, so you can repeat a build from
a terminal. The patcher program runs the builder's scripts itself, or use
your own Python 3.8 or newer:
     "./ASV Patcher" -u builder/asvbuild.py --list
     python3 builder/asvbuild.py --base asv-vanilla-runtime.img.lz \
         --out asv-mytt.img --tos tos306us.img --features x11,ssh \
         --set x11.mode=1280x800
(On a Mac the program is "ASV Patcher.app/Contents/MacOS/ASV Patcher".)


Using the image
---------------
The new image is a whole SCSI disk: 3 GB with most features (they need
the /opt filesystem the patcher adds behind the stock system), 1 GB for an
osarchive base with only kernel patches. Use it as SCSI ID 0, the boot
disk.

Where things are on the image: everything the patcher adds is under /opt
(/opt/sp1 for sp1's own tools, /opt/X11R6, /opt/manx and so on), with its
settings in /etc/opt/sp1 and one directory, /opt/sp1/bin, added to the
PATH. The stock system's own directories stay as they were, apart from
kernel modules, boot scripts and a few links that must have a fixed name.
builder/README.md has the full list.

Nova/Mach64 graphics card: Xnova has 640x480, 800x600 and 1024x768 (the
three seen on a real card so far), the wide 1280x720, 1280x768, 1280x800
and 1360x768, and on a card with 2 or 4 MB of video memory 1280x1024,
1440x900, 1600x900 and 1680x1050, all in 256 colours. A size the card's
memory is too small for becomes 1024x768. If a flat panel shows the
picture off-centre or with a strip missing at one side, run the
monitor's auto-adjust with a desktop on screen. Xnova runs on one real
card so far; reports from others are welcome.

  Hatari, on this computer: press "Run in Hatari..." and choose the image.
      It opens in a window with a graphics card, the network and your mouse
      set up; "Make a desktop shortcut" puts it on the desktop. Shut ASV
      down before closing the window: init 0 as root, until it says
      "System secured for powering down."
      More: https://github.com/slaapliedje/atari-sysv-sp1/blob/main/doc/hatari.md
  MiSTer TT core: copy the image to the SD card and choose it as the
      SCSI 0 hard disk in the core's menu.
  ZuluSCSI / BlueSCSI: choose "Write to: an SD card for a ZuluSCSI" (or
      BlueSCSI) and pick the adapter's SD card (FAT32 or exFAT). The
      patcher writes there:
          HD0.bin        the system disk, SCSI ID 0
          HD1.bin        the data disk, if you picked that option (SCSI ID 1;
                         4 GB or more needs an exFAT card)
          NE4.img        an empty file that makes the adapter's network
                         device (DaynaPORT, over WiFi) appear at SCSI ID 4;
                         only with the Network feature
          zuluscsi.ini   (or bluescsi.ini) with your WiFi network and
                         password; 2.4 GHz networks only, and the adapter
                         needs its WiFi model (ZuluSCSI with the radio
                         module, BlueSCSI on a Pico W or Pico 2 W)
      An .ini already on the card keeps its other settings. Remove any
      other HD0... image from the card, or the adapter may pick that one.
      Put the card in the adapter and switch on the TT.
      From the command line: --card zuluscsi --out /path/to/card
      --wifi-ssid NAME, and the password in ASV_WIFI_PASSWORD.
  Other SD-card SCSI adapters: copy the image onto the card, named as the
      adapter's manual says for SCSI ID 0 (for example HD00_512.hda).
  SCSI2SD, or a real SCSI disk: write the image to the start of the card
      or disk with a raw disk writer: balenaEtcher or Raspberry Pi Imager
      (any OS), Win32 Disk Imager (Windows), or dd (Linux/Mac). The disk
      must be at least as big as the image. This replaces everything on
      it, so double-check you picked the right disk.

Tick "Boot menu at power-up" and the disk asks at every power-up:

    Atari System V:  1 System V   2 TOS
    (System V in 5 s)

System V starts when the countdown runs out, whatever the TT's NVRAM boot
preference says; 2 goes on to the next disk (a TOS disk with its own
hard-disk driver on another SCSI ID, for instance) or to the TOS desktop.
If the NVRAM prefers TOS, TOS becomes the default instead, so BOOTCONF and
setboot still choose what happens when nobody presses a key.

Without the boot menu the TT must be set to boot "Atari System V" (or have
no preference). If it comes up on the TOS desktop with no hard disk, its
NVRAM prefers TOS: set it with BOOTCONF.APP ("TT SVR4") or Atari's
SETBOOT.PRG from a TOS floppy, then switch the TT off and on, or rebuild
the image with the boot menu.

Log in as root; on the osarchive images root has no password, so set one
with passwd before the machine goes on a network. The X11 feature starts a
graphical login on the ATW800/2. SSH listens on port 22 once the network
is up. Shut ASV down (shutdown -y -g0 -i0) before switching the machine
off or closing Hatari.


The manual
----------
Every command the patcher adds has a manual page on the system: man sp1
lists them by topic, man asvcheck (or any other name) shows one. They
are in /opt/sp1/man; on an image that has no man command of its own the
patcher adds a small one. FEATURES.md in this folder describes every
feature: what it installs, its options, and what you can change later.
Hold the mouse over an option in the patcher's window for what it does.

Updating a running system
-------------------------
An ASV you already use does not need a new image for a new or improved
feature. Press "Update a running ASV..." in the patcher's window, give
the system's name or IP address and root's password (leave it empty if
root has none), and press Connect. The list shows what is installed, its
version, and what is new since then; tick what you want and press
Install / update. The options are the ones set in the main window. The
system has to be on your network with telnet and FTP working, as every
ASV has them; nothing else is needed on it. Some features restart the
system when they are done, if you let them; X keeps running while X's
own files change, and the new ones start at that restart. A few
features change the disk itself (the bigger disk with /opt, the data
disk, the boot menu, the kernel patches): those are greyed out and come
only with a new image.

Your settings stay yours. An update starts from the options each feature
was installed with on that system, not from the patcher's defaults. And
what you changed on the system since then (its name, a fixed network
address, the run level, the screen mode, the screen saver, the window
manager, the time server) is kept: before it starts, the patcher asks
whether to keep the system's settings (the default) or use the
patcher's. Either way the log shows the differences, both versions stay
on the system, and there the command

    asvsettings                    what was kept, by feature
    asvsettings diff net           the differences
    asvsettings defaults net       put the patcher's in
    asvsettings keep net           put yours back

switches between them, a feature at a time. Scripts the patcher revises
itself (the X session's scripts in /usr/x11r6/lib/X11/xdm, the login
additions in /etc/opt/sp1/profile) are handled like rpm's: one you edited
stays and the new one is written beside it as FILE.new. The first update
from patcher 1.8.2 or older cannot tell whether you edited them: it
installs the new one and saves yours as FILE.old. asvsettings lists
both. From a terminal, asvlive.py
asks after the update (--settings ask), or takes --settings keep or
--settings defaults.

Telnet and FTP send the password unencrypted: do this on your own
network. The same from a terminal:

    python3 builder/asvlive.py --host NAME --list
    python3 builder/asvlive.py --host NAME --features clock,rsync --reboot

Looking inside an image
-----------------------
"Inspect an image..." in the patcher's window shows what an image or an
SD card's HD0.bin has, without booting it: the features the patcher
installed and their versions against this patcher's (with what is new
since), the system's name, root's home, its users and mounts, and
whether its boot code can start from ACSI and IDE. It only reads the
image. Images built before patcher 1.2 (and stock ones) have no record
of their features. From a terminal:

    python3 builder/asvinspect.py HD0.bin
    python3 builder/asvinspect.py /path/to/the/sd-card

If something goes wrong
-----------------------
The build folder next to your image (asv-mytt.img.work; for an SD card,
the folder the log names at the start) has the full log (build.log) and
ASV's own install log (guest/guest.log). Please include
both when you report a problem:
    https://github.com/slaapliedje/atari-sysv-sp1/issues


Licences and sources
--------------------
Licences are in LICENSES/. Sources:
    https://github.com/slaapliedje/atari-sysv-sp1  the patcher, drivers, X server
    https://github.com/slaapliedje/asv-dropbear    SSH
    https://github.com/slaapliedje/hatari          Hatari (branch tt-dev)
