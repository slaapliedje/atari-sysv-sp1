"""x11: the X trees and sp1's programs from the release directory, the
xdm files from sp1/xserver-r6, the init pieces from sp1/release"""
import os, shutil

SP1 = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))


# Xatw's built-in modes (xserver-r6/hw/atw/atwInit.c), all at 8 bpp
MODES = ("640x480", "800x600", "1024x768", "1280x1024",
         "1280x800", "1440x900", "1680x1050",       # 16:10
         "1280x720", "1360x768", "1600x900")        # 16:9


def run(img, work, log, rel="~/dev/asv-release", default_wm="olvwm", mwm_colour="yes", mode="1024x768"):
    rel = os.path.expanduser(rel)
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True); os.makedirs(pay)
    for f in ("xtrees.cpio", "Xatw", "wmchooser", "atwconf", "ttpanel", "jwm"):
        src = os.path.join(rel, f)
        if not os.path.exists(src):
            raise SystemExit("x11: %s is missing (the release directory; xtrees.cpio comes from the TT's /usr)" % src)
        shutil.copy(src, pay)
    xdm = os.path.join(SP1, "xserver-r6", "xdm")
    for f in ("Xstartup", "Xservers", "xdm-config", "Xsetup_0", "Xsession", "wms", "setwm.sh", "atwkbd.sh", "system.twmrc",
              "Mwm.colour", "mwm.sh", "mwmcolour.sh", "mwminstall.sh"):
        shutil.copy(os.path.join(xdm, f), pay)
    shutil.copy(os.path.join(SP1, "xserver-r6", "jwm", "system.jwmrc"), pay)
    for f in ("xdm.sh", "console.sh"):
        shutil.copy(os.path.join(SP1, "release", f), pay)
    open(os.path.join(pay, "default_wm"), "w").write(default_wm + "\n")
    if mwm_colour not in ("yes", "no"):
        raise SystemExit("x11: mwm_colour is yes or no")
    open(os.path.join(pay, "mwm_colour"), "w").write(("colour" if mwm_colour == "yes" else "mono") + "\n")
    if mode not in MODES:
        raise SystemExit("x11: mode is one of %s" % " ".join(MODES))
    xs = os.path.join(pay, "Xservers")
    t = open(xs).read()
    if t.count("-mode 1024x768") != 1:
        raise SystemExit("x11: xserver-r6/xdm/Xservers has no single -mode 1024x768 to replace")
    open(xs, "w").write(t.replace("-mode 1024x768", "-mode " + mode))
    log("x11 payload (mode %s): xtrees.cpio %d MB, Xatw, wmchooser, atwconf, ttpanel, jwm, xdm files" % (mode, os.path.getsize(os.path.join(rel, "xtrees.cpio")) >> 20))
