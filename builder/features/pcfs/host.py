"""pcfs: the kernel object and mount command from sp1/driver-pcfs/build.sh"""
import os, shutil

FILES = ("pcfs.o", "mount", "fsck", "master.d-pcfs")


def run(img, work, log, build="~/dev/asv/sp1/driver-pcfs"):
    src = os.path.expanduser(build)
    missing = [f for f in FILES if not os.path.exists(os.path.join(src, f))]
    if missing:
        raise SystemExit("pcfs: %s not in %s (sh sp1/driver-pcfs/build.sh)" % (", ".join(missing), src))
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True); os.makedirs(pay)
    for f in FILES:
        shutil.copy(os.path.join(src, f), pay)
    log("pcfs: %s from %s" % (" ".join(FILES), src))
