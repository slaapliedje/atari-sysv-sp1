"""nu: the module against the kernel symbols dlm exported, and nuup.sh"""
import os, shutil, subprocess

SP1 = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
NU = os.path.join(SP1, "driver-nu")


def run(img, work, log):
    exports = os.path.join(os.path.dirname(work), "dlm", "exports")
    if not os.path.exists(exports):
        raise SystemExit("nu: the dlm feature's exports are missing (%s)" % exports)
    pay = os.path.join(work, "payload"); os.makedirs(pay, exist_ok=True)
    r = subprocess.run(["sh", os.path.join(NU, "mkmod.sh"), exports, pay], capture_output=True, text=True)
    open(os.path.join(work, "mkmod.out"), "w").write(r.stdout + r.stderr)
    if r.returncode or not os.path.exists(os.path.join(pay, "nu")):
        raise SystemExit("nu module build failed: see %s/mkmod.out" % work)
    for f in ("nuup.sh", "strcf.nu"):
        shutil.copy(os.path.join(NU, f), pay)
    log("nu module built: %d bytes" % os.path.getsize(os.path.join(pay, "nu")))
