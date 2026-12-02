"""dlm: build the loader against the image's kernel, stage the payload"""
import os, shutil, subprocess, sys

SP1 = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
DLM = os.path.join(SP1, "dlm", "asv")


def run(img, work, log):
    unix = os.path.join(work, "unix")
    open(unix, "wb").write(img.stand.read("unix"))
    log("building the loader against this image's /stand/unix (%d bytes)" % os.path.getsize(unix))
    r = subprocess.run(["sh", os.path.join(DLM, "build.sh")], env=dict(os.environ, ASV_KERNEL=unix),
                       capture_output=True, text=True)
    open(os.path.join(work, "build.out"), "w").write(r.stdout + r.stderr)
    if r.returncode:
        raise SystemExit("dlm build failed: see %s/build.out" % work)
    b = os.path.join(DLM, "build")
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True)
    os.makedirs(os.path.join(pay, "master.d"))
    for f in ("DLM.o", "spare.o", "mkksym", "modadmin", "install.sh"):
        shutil.copy(os.path.join(b, f), pay)
    for f in os.listdir(os.path.join(b, "master.d")):
        shutil.copy(os.path.join(b, "master.d", f), os.path.join(pay, "master.d"))
    shutil.copy(os.path.join(DLM, "dlm.init"), pay)
    shutil.copy(os.path.join(b, "exports"), work)          # for the modules' features
    log("loader payload staged (%d kernel symbols exported)" % sum(1 for _ in open(os.path.join(b, "exports"))))
