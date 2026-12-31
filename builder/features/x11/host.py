"""x11: the X trees and sp1's programs from the release directory, the
xdm files from sp1/xserver-r6, the init pieces from sp1/release"""
import json, os, shutil

SP1 = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))


# the screen sizes Xatw has built in (xserver-r6/hw/atw/atwInit.c), all at
# 8 bpp: feature.json's choices, which the patcher's window offers too
MODES = json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "feature.json")))["choices"]["mode"]


# from sp1/xserver-r6/xdm; mkbundle.py packs these
XDM_FILES = ("Xstartup", "Xreset", "Xservers", "xdm-config", "Xsetup_0", "Xsession", "wms", "setwm.sh", "atwkbd.sh",
             "system.twmrc", "Mwm.colour", "mwm.sh", "mwmcolour.sh", "mwminstall.sh")

# old place -> new, the longer names first
MOVED = (("/usr/local/lib/sp1/xdm", "/etc/opt/sp1/boot/xdm"),
         ("/usr/local/lib/sp1/console", "/etc/opt/sp1/boot/console"),
         ("/usr/local/lib/sp1", "/opt/sp1/lib"),
         ("/usr/bin/mwmcolour", "/opt/sp1/bin/mwmcolour"),
         ("/etc/sp1/", "/etc/opt/sp1/"))


def run(img, work, log, rel="~/dev/asv-release", default_wm="olvwm-panel", mwm_colour="yes", mode="1024x768", panel="yes",
        saver="matrix", saver_minutes="10", remote_login="no"):
    rel = os.path.expanduser(rel)
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True); os.makedirs(pay)
    # the X trees (32 MB, the stock X11R6.3 and OpenWindows files) are the
    # same in every version: a running system that has x11 keeps its own,
    # which on a TT's network saves a quarter of an hour
    trees = not getattr(img, "installed", {}).get("x11")
    for f in ("xtrees.cpio", "Xatw", "wmchooser", "atwconf", "ttpanel", "jwm", "ttlogout"):
        if f == "xtrees.cpio" and not trees:
            continue
        src = os.path.join(rel, f)
        if not os.path.exists(src):
            raise SystemExit("x11: %s is missing (the release directory; xtrees.cpio comes from the TT's /usr)" % src)
        shutil.copy(src, pay)
    # Xnova, the Nova/Mach64's server: in release directories from 2026-12-10 on
    if os.path.exists(os.path.join(rel, "Xnova")):
        shutil.copy(os.path.join(rel, "Xnova"), pay)
    # Xcd2, the Crazy Dots II's server: in release directories from 2026-12-31 on
    if os.path.exists(os.path.join(rel, "Xcd2")):
        shutil.copy(os.path.join(rel, "Xcd2"), pay)
    # xfuji with -root and -repeat (Xsetup_0 uses them): from 2026-12-26 on;
    # the one in xtrees.cpio is older
    src = os.path.join(rel, "xfuji")
    if not os.path.exists(src):
        raise SystemExit("x11: %s is missing (xserver-r6/build.sh makes it: work/xc/programs/xfuji)" % src)
    shutil.copy(src, pay)
    # usbconf, USB in a window: in release directories from 2026-12-21 on
    if os.path.exists(os.path.join(rel, "usbconf")):
        shutil.copy(os.path.join(rel, "usbconf"), pay)
    # xmatrix, the Matrix screen saver: in release directories from 2026-12-22 on
    if saver not in ("matrix", "blank"):
        raise SystemExit("x11: saver is matrix or blank")
    if os.path.exists(os.path.join(rel, "xmatrix")):
        shutil.copy(os.path.join(rel, "xmatrix"), pay)
    elif saver == "matrix":
        log("x11: no xmatrix in %s: the screen will blank instead" % rel)
        saver = "blank"
    if not str(saver_minutes).isdigit() or not 1 <= int(saver_minutes) <= 600:
        raise SystemExit("x11: saver_minutes is a number from 1 to 600")
    # line 2: the idle time in seconds (Xsetup_0 and Xsession read it)
    open(os.path.join(pay, "saver"), "w").write("%s\n%d\n" % (saver, int(saver_minutes) * 60))
    xdm = os.path.join(SP1, "xserver-r6", "xdm")
    for f in XDM_FILES:
        shutil.copy(os.path.join(xdm, f), pay)
    shutil.copy(os.path.join(SP1, "xserver-r6", "jwm", "system.jwmrc"), pay)
    for f in ("xdm.sh", "console.sh"):
        shutil.copy(os.path.join(SP1, "release", f), pay)
    # these files are the card image's too, and name its places: here
    # they get the System V ABI's (/opt/sp1, /etc/opt/sp1)
    for f in ("Xsession", "wms", "Xservers", "mwm.sh", "mwmcolour.sh", "mwminstall.sh", "xdm.sh", "console.sh"):
        p = os.path.join(pay, f)
        t = open(p).read()
        for old, new in MOVED:
            t = t.replace(old, new)
        if "/usr/local/lib/sp1" in t or "/etc/sp1" in t:
            raise SystemExit("x11: %s still names an old place" % f)
        open(p, "w", newline="\n").write(t)
    # remote logins (XDMCP): xdm answers other machines' X servers on UDP
    # port 177 and shows them its login box
    if remote_login not in ("yes", "no"):
        raise SystemExit("x11: remote_login is yes or no")
    if remote_login == "yes":
        p = os.path.join(pay, "xdm-config")
        t = open(p).read()
        t = t.replace("! no XDMCP: local display only\nDisplayManager.requestPort:\t0\n",
                      "! XDMCP: other machines' X servers may ask for a login (X -query)\n"
                      "DisplayManager.requestPort:\t177\n")
        if "requestPort:\t177" not in t:
            raise SystemExit("x11: xdm-config has no requestPort line to change")
        open(p, "w", newline="\n").write(t)
        open(os.path.join(pay, "Xaccess"), "w", newline="\n").write(
            "# any host may ask for a login box (the patcher's x11 remote_login)\n*\n")
    if panel not in ("yes", "no"):
        raise SystemExit("x11: panel is yes or no")
    if panel == "no":
        # no "OpenLook + panel" session on the login screen
        wms = os.path.join(pay, "wms")
        t = open(wms).read().split("\n")
        open(wms, "w", newline="\n").write("\n".join(l for l in t if not l.startswith("olvwm-panel\t")))
        if default_wm == "olvwm-panel":
            default_wm = "olvwm"
    open(os.path.join(pay, "default_wm"), "w", newline="\n").write(default_wm + "\n")
    if mwm_colour not in ("yes", "no"):
        raise SystemExit("x11: mwm_colour is yes or no")
    open(os.path.join(pay, "mwm_colour"), "w", newline="\n").write(("colour" if mwm_colour == "yes" else "mono") + "\n")
    if mode not in MODES:
        raise SystemExit("x11: mode is one of %s" % " ".join(MODES))
    xs = os.path.join(pay, "Xservers")
    t = open(xs).read()
    if t.count("-mode 1024x768") != 1:
        raise SystemExit("x11: xserver-r6/xdm/Xservers has no single -mode 1024x768 to replace")
    open(xs, "w", newline="\n").write(t.replace("-mode 1024x768", "-mode " + mode))
    log("x11 payload (mode %s): %sXatw, wmchooser, atwconf, ttpanel, jwm, xdm files"
        % (mode, "xtrees.cpio %d MB, " % (os.path.getsize(os.path.join(rel, "xtrees.cpio")) >> 20) if trees
           else "(the system's X trees kept) "))
