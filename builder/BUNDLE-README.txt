ASV patcher
===========

Builds an Atari System V disk image for a TT030 (or Hatari, or the MiSTer
TT core) from a stock ASV image and the features you pick: all the TT-RAM,
the loadable drivers, networking, X11R6.3 on the ATW800/2, SSH, AMIX
programs, Motif, CDE. Nothing is compiled on your computer: the ASV
programs are prebuilt in builder/bundle/, and the build runs ASV itself in
the bundled Hatari, hidden, to install them.

You need
--------
- Python 3.8 or newer, and for the window PySide6:  pip install PySide6
- your own TOS 3.06 ROM image (TT TOS)
- a stock ASV image to start from, e.g. the 1.1-06 runtime image from
  osarchive (the base is never changed; a new image is written)
- an internet connection for the amx feature and what needs it (ssh, apkg,
  motif, cde): AMIX's libraries are Commodore's and not shipped here, so
  the build downloads AMIX 2.1's core package from pkg.amigaux.org (11 MB,
  once; checked against the catalog's MD5) and makes amx.tar from it

Running it
----------
  python3 builder/asvgui.py         (the window)
  python3 builder/asvbuild.py --list
  python3 builder/asvbuild.py --base BASE.img --out NEW.img \
      --features x11,ssh --tos tos306us.img --set x11.mode=1280x800

A build with guest features takes 15 to 40 minutes: Hatari boots ASV, the
install scripts run, ASV shuts down and the image is checked. The log
says what each step did; the build folder (NEW.img.work) keeps the rest.

Licences are in LICENSES/. Sources: https://github.com/slaapliedje/sp1
(the patcher, drivers and X server), .../asv-dropbear, .../hatari (tt-dev).
