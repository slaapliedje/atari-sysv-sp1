"""tmod: the static MOD player from sp1/tmod/build.sh"""
import os, shutil


def run(img, work, log, tmod="~/dev/asv/sp1/tmod/tmod"):
    src = os.path.expanduser(tmod)
    if not os.path.isfile(src):
        raise SystemExit("tmod: %s not built (sh sp1/tmod/build.sh)" % src)
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True); os.makedirs(pay)
    shutil.copy(src, os.path.join(pay, "tmod"))
    log("tmod: %s (%d bytes)" % (src, os.path.getsize(src)))
