"""tosrun: the static TOS program runner from sp1/tosrun/build.sh"""
import os, shutil


def run(img, work, log, tosrun="~/dev/asv/sp1/tosrun/tosrun"):
    src = os.path.expanduser(tosrun)
    if not os.path.isfile(src):
        raise SystemExit("tosrun: %s not built (sh sp1/tosrun/build.sh)" % src)
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True); os.makedirs(pay)
    shutil.copy(src, os.path.join(pay, "tosrun"))
    log("tosrun: %s (%d bytes)" % (src, os.path.getsize(src)))
