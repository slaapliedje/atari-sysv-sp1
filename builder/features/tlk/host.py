"""tlk: the module against the kernel symbols dlm exported"""
import os, subprocess

SP1 = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))


def run(img, work, log):
    exports = os.path.join(os.path.dirname(work), "dlm", "exports")
    if not os.path.exists(exports):
        raise SystemExit("tlk: the dlm feature's exports are missing (%s)" % exports)
    pay = os.path.join(work, "payload"); os.makedirs(pay, exist_ok=True)
    r = subprocess.run(["sh", os.path.join(SP1, "driver-tlk", "mkmod.sh"), exports, pay], capture_output=True, text=True)
    open(os.path.join(work, "mkmod.out"), "w").write(r.stdout + r.stderr)
    if r.returncode or not os.path.exists(os.path.join(pay, "tlk")):
        raise SystemExit("tlk module build failed: see %s/mkmod.out" % work)
    log("tlk module built: %d bytes" % os.path.getsize(os.path.join(pay, "tlk")))
