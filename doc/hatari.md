# Atari System V on your desktop, in Hatari

An image made by the [ASV patcher](https://github.com/slaapliedje/atari-sysv-sp1/releases)
runs in a window on Linux, Windows or a Mac. No Atari needed: the patcher
brings the right Hatari with it.

## What you need

- **The patcher**, unpacked (on Windows: right-click the zip, *Extract All*).
- **An image you built with it.** For a desktop, tick at least **X11R6.3**,
  **Network set-up** and **Passwords**, and set root's password. *Motif* or
  *CDE* give you a fuller desktop, *SSH server* a way in from your computer.
- **A TOS 3.06 ROM image** (`tos306us.img`), the same file the patcher asked
  for when it built the image. EmuTOS will not do.

A stock Hatari does not run Atari System V. Use the one in the patcher
(`builder/bundle/hatari`) or a build from
[our fork](https://github.com/slaapliedje/hatari/releases).

## Starting it

Put these three in one folder of your own: the image (called `myasv.img` here),
`tos306us.img`, and a small start file from the list below. **Change the first
path** in it to where you unpacked the patcher. If your image was built with the
data disk option, also add `--scsi 1=myasv-data.img` and keep that file there too.

### Windows

Save as `asv.bat` and double-click it. For the desktop, right-click it and
choose *Show more options*, *Send to*, *Desktop (create shortcut)*.

```bat
@echo off
set PATCHER=C:\asv-patcher-1.6.4
cd /d "%~dp0"
"%PATCHER%\builder\bundle\hatari\hatari.exe" --machine tt --tos tos306us.img --cpuclock 32 --mmu on --addr24 off --fpu 68882 --cpu-exact off --compatible off --data-cache off --memsize 4 --ttram 32 --monitor vga --harddrive none --fast-boot on --confirm-quit yes --statusbar off --mouse-abs on --max-width 1279 --max-height 1023 --vme atw800 --scsi 0=myasv.img --scsi-net 4=slirp,hostfwd=tcp:2222-:22,hostfwd=tcp:2323-:23
```

### Linux

Save as `asv.sh`, run `chmod +x asv.sh` once, then `./asv.sh`.

```sh
#!/bin/sh
PATCHER=$HOME/asv-patcher-1.6.4
cd "$(dirname "$0")" || exit 1
exec "$PATCHER/builder/bundle/hatari/hatari" --machine tt --tos tos306us.img \
  --cpuclock 32 --mmu on --addr24 off --fpu 68882 --cpu-exact off --compatible off \
  --data-cache off --memsize 4 --ttram 32 --monitor vga --harddrive none --fast-boot on \
  --confirm-quit yes --statusbar off --mouse-abs on --max-width 1279 --max-height 1023 \
  --vme atw800 --scsi 0=myasv.img \
  --scsi-net 4=slirp,hostfwd=tcp:2222-:22,hostfwd=tcp:2323-:23
```

### Mac

The same as for Linux, saved as `asv.command`, with this program path instead:

```sh
exec "$PATCHER/builder/bundle/hatari/Hatari.app/Contents/MacOS/Hatari" --machine tt ...
```

If macOS refuses to start it, run this once in Terminal:
`xattr -dr com.apple.quarantine ~/asv-patcher-1.6.4`

## Using it

- **It starts at the speed of a real TT:** about three minutes to the login
  screen. Leave the keyboard alone until then. The window shows the TT's text
  screen first and changes to the graphics card's picture by itself.
- **Log in** as root with the password you set. In the OpenLook window managers,
  click a window before you type in it.
- **The mouse** needs no capturing: ASV's pointer follows yours.
- **AltGr+X** (AltGr is the right Alt key) runs the TT as fast as your computer can, and back. Good for
  long installs; the clock in ASV runs fast meanwhile.
- **AltGr+F** is full screen, **F12** Hatari's own menu.
- **Network:** ASV reaches the internet through your computer. From your
  computer, with the SSH feature: `ssh -p 2222 root@localhost`, and to copy a
  file, `scp -O -P 2222 FILE root@localhost:/tmp`. Telnet is
  `telnet localhost 2323`. Other computers cannot reach these ports.
- **More memory:** if the image has the *Kernel: all the TT-RAM* feature,
  change `--ttram 32` to `--ttram 128`, or up to 256.

## Shutting down

ASV writes to the image, so do not just close the window. In a terminal, as root:

    init 0

Wait for **System secured for powering down.** (about a minute), then close
Hatari. If it was closed too early, nothing is lost as a rule, but the next start
checks the disks, which takes minutes. Keep a copy of the image before trying
anything risky, and never open one image in two Hataris at once.

## If something is wrong

| You see | Try |
|---|---|
| "Boot:" and nothing more | A key or click came too early. Close Hatari and start again, hands off |
| Only the text screen, "Console login:" | The image has no X, or was built without the X11 feature. Log in there |
| A long wait at "checking it (this can take minutes)" | A disk was not shut down cleanly. Let it finish; AltGr+X makes it quick |
| Clicks land beside the pointer | Leave `--statusbar off` in the command |
| "Address already in use" | Another program has port 2222 or 2323: change the number in the command |
