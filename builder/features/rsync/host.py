"""rsync: the static rsync from sp1/rsync/build.sh"""
import os, shutil


def run(img, work, log, rsync="~/dev/asv/sp1/rsync/work/rsync"):
    src = os.path.expanduser(rsync)
    if not os.path.isfile(src):
        raise SystemExit("rsync: %s not built (sh sp1/rsync/build.sh)" % src)
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True); os.makedirs(pay)
    shutil.copy(src, os.path.join(pay, "rsync"))
    log("rsync: %s (%d bytes)" % (src, os.path.getsize(src)))
