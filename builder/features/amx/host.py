"""amx: the module against the kernel symbols the loader exports (drivers), and amx.tar"""
import os, shutil, subprocess

SP1 = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))


def run(img, work, log, amx_tar="~/dev/asv-release/amix/amx.tar"):
    exports = os.path.join(os.path.dirname(work), "drivers", "exports")
    if not os.path.exists(exports):
        raise SystemExit("amx: the drivers feature's exports are missing (%s)" % exports)
    tar = os.path.expanduser(amx_tar)
    if not os.path.exists(tar):
        raise SystemExit("amx: %s is missing (sp1/amix/mksysroot.sh makes it from AMIX 2.1's core package)" % tar)
    pay = os.path.join(work, "payload"); os.makedirs(pay, exist_ok=True)
    r = subprocess.run(["sh", os.path.join(SP1, "driver-amix", "mkmod.sh"), exports, pay],
                       capture_output=True, text=True)
    open(os.path.join(work, "mkmod.out"), "w").write(r.stdout + r.stderr)
    if r.returncode or not os.path.exists(os.path.join(pay, "amx")):
        raise SystemExit("amx module build failed: see %s/mkmod.out" % work)
    # the libraries read AMIX's own login records (see amixify.py); same length,
    # and a tar header's checksum does not cover the contents
    d = open(tar, "rb").read()
    for f in (b"utmp", b"wtmp"):
        d = d.replace(b"/var/adm/" + f, b"/var/amx/" + f)
    open(os.path.join(pay, "amx.tar"), "wb").write(d)
    log("amx module built: %d bytes; amx.tar %d bytes" % (os.path.getsize(os.path.join(pay, "amx")), os.path.getsize(tar)))
