"""tosrun: the TOS program runner and tosgem, its GEM half on X, from
sp1/tosrun/build.sh gem; the Bitstream outlines from the X11R6.3 sources"""
import os, shutil

PROGS = ("tosrun", "tosgem")


def font_files(fonts):
    """the outlines, their notice (their licence wants it kept with them) and
    the list the X server reads"""
    names = sorted(f for f in os.listdir(fonts) if f.endswith(".spd"))
    return names + ["COPYRIGHT", "fonts.scale"]


def run(img, work, log, tosrun="~/dev/asv/sp1/tosrun",
        fonts="~/dev/asv/sp1/xserver-r6/work/xc/fonts/scaled/Speedo"):
    tosrun, fonts = os.path.expanduser(tosrun), os.path.expanduser(fonts)
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True); os.makedirs(os.path.join(pay, "Speedo"))
    for f in PROGS:
        src = os.path.join(tosrun, f)
        if not os.path.isfile(src):
            raise SystemExit("tosrun: %s not built (sh sp1/tosrun/build.sh gem)" % src)
        shutil.copy(src, os.path.join(pay, f))
    if not os.path.isfile(os.path.join(fonts, "fonts.scale")):
        raise SystemExit("tosrun: no Speedo fonts in %s" % fonts)
    for f in font_files(fonts):
        shutil.copy(os.path.join(fonts, f), os.path.join(pay, "Speedo", f))
    log("tosrun: tosrun, tosgem and %d outline fonts" % (len(font_files(fonts)) - 2))
