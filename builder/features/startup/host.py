"""startup: the options for the install script"""
import os, shutil


def run(img, work, log, ps_cache="keep", nfs="auto"):
    if ps_cache not in ("keep", "rebuild"):
        raise SystemExit("startup: ps_cache must be keep or rebuild")
    if nfs not in ("auto", "always"):
        raise SystemExit("startup: nfs must be auto or always")
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True); os.makedirs(pay)
    with open(os.path.join(pay, "options"), "w", newline="\n") as f:
        f.write("ps=%s\nnfs=%s\n" % (ps_cache, nfs))
    log("startup: ps cache %s, NFS %s" % (ps_cache, nfs))
