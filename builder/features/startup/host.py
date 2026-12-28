"""startup: the options for the install script"""
import os, shutil


def run(img, work, log, ps_cache="keep", nfs="auto", lp="auto", maint_wait="2", shutdown="off"):
    if ps_cache not in ("keep", "rebuild"):
        raise SystemExit("startup: ps_cache must be keep or rebuild")
    if nfs not in ("auto", "always"):
        raise SystemExit("startup: nfs must be auto or always")
    if lp not in ("auto", "always"):
        raise SystemExit("startup: lp must be auto or always")
    maint_wait = str(maint_wait)
    if maint_wait not in ("1", "2", "3", "5"):
        raise SystemExit("startup: maint_wait must be 1, 2, 3 or 5 (seconds)")
    if shutdown not in ("off", "single"):
        raise SystemExit("startup: shutdown must be off or single")
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True); os.makedirs(pay)
    with open(os.path.join(pay, "options"), "w", newline="\n") as f:
        f.write("ps=%s\nnfs=%s\nlp=%s\nmaint=%s\ndown=%s\n" % (ps_cache, nfs, lp, maint_wait, shutdown))
    log("startup: ps cache %s, NFS %s, print scheduler %s, %s s for <Delete>, plain shutdown: %s" % (ps_cache, nfs, lp, maint_wait, shutdown))
