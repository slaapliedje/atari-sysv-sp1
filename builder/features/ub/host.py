"""ub: the module against the kernel symbols dlm exported, driver-ub's
installer with dlm's empty driver object as its kernel part, and ubtool"""
import os, shutil, subprocess

SP1 = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
UB = os.path.join(SP1, "driver-ub")
# what driver-ub/install.sh reads (its cat line) and installs
FILES = ("install.sh ub.init ub.default master.d-ub ub.c ub.h ub_io.c usb.c usb.h usb_defs.h "
         "usb_api.h hub.c hub.h ucd.c udd.c isp116x.c isp116x.h ubstor.c ubstor.h ubhid.c "
         "ubhid.h ubioc.h").split()


def run(img, work, log, bus=""):
    exports = os.path.join(os.path.dirname(work), "dlm", "exports")
    spare = os.path.join(os.path.dirname(work), "dlm", "payload", "spare.o")
    for f in (exports, spare):
        if not os.path.exists(f):
            raise SystemExit("ub: the dlm feature's %s is missing" % f)
    if bus not in ("", "lightning", "netusbee"):
        raise SystemExit("ub: bus is lightning, netusbee or empty, not %r" % bus)
    tool = os.path.join(UB, "ubtool")
    if not os.path.exists(tool):
        raise SystemExit("ub: no driver-ub/ubtool (built for the release card)")
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True)
    os.makedirs(pay)
    r = subprocess.run(["sh", os.path.join(UB, "mkmod.sh"), exports, pay], capture_output=True, text=True)
    open(os.path.join(work, "mkmod.out"), "w").write(r.stdout + r.stderr)
    if r.returncode or not os.path.exists(os.path.join(pay, "ub")):
        raise SystemExit("ub module build failed: see %s/mkmod.out" % work)
    os.rename(os.path.join(pay, "ub"), os.path.join(pay, "ub.mod"))
    os.makedirs(os.path.join(pay, "driver"))
    for f in FILES:
        shutil.copy(os.path.join(UB, f), os.path.join(pay, "driver", f))
    shutil.copy(tool, os.path.join(pay, "driver", "ubtool"))
    # the kernel part: no driver code, only the rows the module fills
    shutil.copy(spare, os.path.join(pay, "driver", "ub.pc.o"))
    open(os.path.join(pay, "bus"), "w").write(bus + "\n")
    log("ub module built: %d bytes; bus %s" % (os.path.getsize(os.path.join(pay, "ub.mod")), bus or "(the kernel's choice)"))
