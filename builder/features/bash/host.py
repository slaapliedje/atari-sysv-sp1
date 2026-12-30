"""bash: the static GNU bash 5.2 from sp1/bash/build.sh, and its formatted
manual page (bash.cat1, next to the program)"""
import os, shutil


def run(img, work, log, bash="~/dev/asv/sp1/bash/work/bash"):
    src = os.path.expanduser(bash)
    cat = os.path.join(os.path.dirname(src), "bash.cat1")
    for f in (src, cat):
        if not os.path.isfile(f):
            raise SystemExit("bash: %s not built (sh sp1/bash/build.sh)" % f)
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True); os.makedirs(pay)
    shutil.copy(src, os.path.join(pay, "bash"))
    shutil.copy(cat, os.path.join(pay, "bash.1"))
    log("bash: %s (%d bytes)" % (src, os.path.getsize(src)))
