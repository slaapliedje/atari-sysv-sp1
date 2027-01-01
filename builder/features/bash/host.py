"""bash: the static GNU bash 5.2 from sp1/bash/build.sh, and its formatted
manual page (bash.cat1, next to the program)"""
import os, shutil


def run(img, work, log, bash="~/dev/asv/sp1/bash/work/bash", login_shell="new"):
    src = os.path.expanduser(bash)
    cat = os.path.join(os.path.dirname(src), "bash.cat1")
    for f in (src, cat):
        if not os.path.isfile(f):
            raise SystemExit("bash: %s not built (sh sp1/bash/build.sh)" % f)
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True); os.makedirs(pay)
    shutil.copy(src, os.path.join(pay, "bash"))
    shutil.copy(cat, os.path.join(pay, "bash.1"))
    if login_shell not in ("new", "keep"):
        raise SystemExit("bash: login_shell must be new or keep, not %s" % login_shell)
    with open(os.path.join(pay, "options"), "w", newline="\n") as f:   # LF on Windows too
        f.write("login_shell=%s\n" % login_shell)
    log("bash: %s (%d bytes)" % (src, os.path.getsize(src)))
