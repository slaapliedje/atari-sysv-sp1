"""x11: the X trees and sp1's programs from the release directory, the
xdm files from sp1/xserver-r6, the init pieces from sp1/release"""
import json, os, shutil

SP1 = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))


# the screen sizes Xatw has built in (xserver-r6/hw/atw/atwInit.c), all at
# 8 bpp: feature.json's choices, which the patcher's window offers too
MODES = json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "feature.json")))["choices"]["mode"]


# old place -> new, the longer names first
MOVED = (("/usr/local/lib/sp1/xdm", "/etc/opt/sp1/boot/xdm"),
         ("/usr/local/lib/sp1/console", "/etc/opt/sp1/boot/console"),
         ("/usr/local/lib/sp1", "/opt/sp1/lib"),
         ("/usr/bin/mwmcolour", "/opt/sp1/bin/mwmcolour"),
         ("/etc/sp1/", "/etc/opt/sp1/"))


def run(img, work, log, rel="~/dev/asv-release", default_wm="olvwm-panel", mwm_colour="yes", mode="1024x768", panel="yes"):
    rel = os.path.expanduser(rel)
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True); os.makedirs(pay)
    for f in ("xtrees.cpio", "Xatw", "wmchooser", "atwconf", "ttpanel", "jwm"):
        src = os.path.join(rel, f)
        if not os.path.exists(src):
            raise SystemExit("x11: %s is missing (the release directory; xtrees.cpio comes from the TT's /usr)" % src)
        shutil.copy(src, pay)
    # Xnova, the Nova/Mach64's server: in release directories from 2026-12-10 on
    if os.path.exists(os.path.join(rel, "Xnova")):
        shutil.copy(os.path.join(rel, "Xnova"), pay)
    # usbconf, USB in a window: in release directories from 2026-12-21 on
    if os.path.exists(os.path.join(rel, "usbconf")):
        shutil.copy(os.path.join(rel, "usbconf"), pay)
    xdm = os.path.join(SP1, "xserver-r6", "xdm")
    for f in ("Xstartup", "Xservers", "xdm-config", "Xsetup_0", "Xsession", "wms", "setwm.sh", "atwkbd.sh", "system.twmrc",
              "Mwm.colour", "mwm.sh", "mwmcolour.sh", "mwminstall.sh"):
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
    log("x11 payload (mode %s): xtrees.cpio %d MB, Xatw, wmchooser, atwconf, ttpanel, jwm, xdm files" % (mode, os.path.getsize(os.path.join(rel, "xtrees.cpio")) >> 20))
