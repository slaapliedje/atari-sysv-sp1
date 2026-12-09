ASV patcher
===========

Makes an Atari System V disk image for a TT030 (a real one, the MiSTer TT
core, or Hatari) from a stock ASV image plus the extras you pick: all of
the TT-RAM, the loadable drivers (network cards, USB, transputer links),
networking with DHCP, X11R6.3 on the ATW800/2 graphics card (modern 16:9
and 16:10 screen sizes included), SSH, AMIX programs, Motif and CDE.

Nothing is compiled on your computer. The ASV programs come prebuilt in
this bundle, and the patcher installs them by running ASV itself in the
bundled Hatari, out of sight.


What you need
-------------
1. Python 3.10 to 3.15 (the window's Qt library, PySide6, supports those;
   the command line alone works from Python 3.8).
     Windows and Mac: https://www.python.org/downloads/
       (Windows: tick "Add python.exe to PATH" in the installer.
        Mac: the python3 that comes with macOS is 3.9, too old; install
        python.org's or Homebrew's, and the launcher finds it.)
     Linux: your system's python3 package.
   The patcher's window also needs PySide6 (Qt for Python). The launcher
   offers to install it for you the first time; it's about 200 MB.

2. Your own TOS 3.06 ROM image (TT TOS), e.g. tos306us.img. It isn't
   included because it's Atari's.

3. A stock ASV disk image to start from. The 1.1-06 images at
     http://osarchive.ftp.sh/os/asv/diskimages/  (http only)
   work: asv-vanilla-runtime.img.lz is the smallest. The patcher reads the
   .lz file directly, and it never changes the image you start from; it
   always writes a new one.

4. An internet connection, if you pick AMIX programs or anything that
   needs them (SSH, apkg, Motif, CDE). AMIX's libraries are Commodore's, so
   they aren't included. The patcher downloads AMIX 2.1's core package from
   pkg.amigaux.org once (11 MB), checks it, and keeps it for later builds.


Making an image
---------------
1. Unzip this bundle anywhere.

2. Start the patcher:
     Windows: double-click "ASV Patcher.bat"
     Mac:     double-click "ASV Patcher.command". If macOS says it can't
              be opened, right-click it, choose Open, then Open again.
     Linux:   run ./asv-patcher.sh

3. In the window:
     - Base image: the stock ASV image (.img or .img.lz).
     - New image: where to write yours, e.g. asv-mytt.img.
     - TOS ROM: your TOS 3.06 image.
     - Tick the features you want. Anything a feature needs is ticked
       for you and greyed out. Click a feature to see what it does and to
       set its options, such as screen size, window manager, network card
       or TT-RAM size.

4. Click Build. The log shows each step. Hatari boots ASV in the
   background, installs your picks, and shuts ASV down cleanly. Depending
   on your computer this takes from a few minutes to half an hour. When the
   log ends with "done", your image is ready.

The window shows the matching command line, so you can repeat a build from
a terminal:
     python3 builder/asvbuild.py --list
     python3 builder/asvbuild.py --base asv-vanilla-runtime.img.lz \
         --out asv-mytt.img --tos tos306us.img --features x11,ssh \
         --set x11.mode=1280x800


Using the image
---------------
The new image is a whole SCSI disk, 1 GB for the osarchive bases. Use it
as SCSI ID 0, the boot disk.

  Hatari (our fork is in builder/bundle/hatari/, or any TT-capable Hatari):
      hatari --machine tt --tos tos306us.img --scsi 0=asv-mytt.img
  MiSTer TT core: copy the image to the SD card and choose it as the
      SCSI 0 hard disk in the core's menu.
  BlueSCSI / ZuluSCSI and similar SD-card SCSI adapters: copy the image
      onto the adapter's card, named as its manual says for SCSI ID 0
      (for example HD00_512.hda).
  SCSI2SD, or a real SCSI disk: write the image to the start of the card
      or disk with a raw disk writer: balenaEtcher or Raspberry Pi Imager
      (any OS), Win32 Disk Imager (Windows), or dd (Linux/Mac). The disk
      must be at least as big as the image. This replaces everything on
      it, so double-check you picked the right disk.

Log in as root; on the osarchive images root has no password, so set one
with passwd before the machine goes on a network. The X11 feature starts a
graphical login on the ATW800/2. SSH listens on port 22 once the network
is up. Shut ASV down (shutdown -y -g0 -i0) before switching the machine
off or closing Hatari.


If something goes wrong
-----------------------
The build folder next to your image (asv-mytt.img.work) has the full log
(build.log) and ASV's own install log (guest/guest.log). Please include
both when you report a problem:
    https://github.com/slaapliedje/atari-sysv-sp1/issues


Licences and sources
--------------------
Licences are in LICENSES/. Sources:
    https://github.com/slaapliedje/atari-sysv-sp1  the patcher, drivers, X server
    https://github.com/slaapliedje/asv-dropbear    SSH
    https://github.com/slaapliedje/hatari          Hatari (branch tt-dev)
