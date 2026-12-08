"""amx: the module against the kernel symbols the loader exports (drivers), and amx.tar"""
import os, shutil, subprocess

SP1 = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))


def amx_tar_bytes(amx_tar, log):
    """AMIX 2.1's shared libraries for /usr/amx (Commodore's, so never in a
    download): an amx.tar, or made here from core-2.1.pkg (a path, or with
    amx_tar empty fetched from pkg.amigaux.org and kept in the user's cache)"""
    import importlib.util
    spec = importlib.util.spec_from_file_location("amxtar", os.path.join(SP1, "amix", "amxtar.py"))
    amxtar = importlib.util.module_from_spec(spec); spec.loader.exec_module(amxtar)
    if not amx_tar:
        cache = os.path.join(os.path.expanduser("~"), ".cache", "asv-patcher")
        log("amx: AMIX 2.1's core package from %s (cached in %s)" % (amxtar.SERVER, cache))
        return amxtar.make(amxtar.fetch(cache, log), log)
    p = os.path.expanduser(amx_tar)
    if not os.path.exists(p):
        raise SystemExit("amx: %s is missing (leave amx_tar empty to fetch AMIX's core package)" % p)
    if p.endswith(".pkg"):
        return amxtar.make(open(p, "rb").read(), log)
    return open(p, "rb").read()


def run(img, work, log, amx_tar="", module=""):
    pay = os.path.join(work, "payload"); os.makedirs(pay, exist_ok=True)
    if module:                          # a release bundle's (kernel-independent, as drivers')
        shutil.copy(module, os.path.join(pay, "amx"))
    else:
        build_module(work, pay)
    # the libraries read AMIX's own login records (see amixify.py); same length,
    # and a tar header's checksum does not cover the contents
    d = amx_tar_bytes(amx_tar, log)
    for f in (b"utmp", b"wtmp"):
        d = d.replace(b"/var/adm/" + f, b"/var/amx/" + f)
    open(os.path.join(pay, "amx.tar"), "wb").write(d)
    log("amx module %d bytes; amx.tar %d bytes" % (os.path.getsize(os.path.join(pay, "amx")), len(d)))


def build_module(work, pay):
    exports = os.path.join(os.path.dirname(work), "drivers", "exports")
    if not os.path.exists(exports):
        raise SystemExit("amx: the drivers feature's exports are missing (%s)" % exports)
    r = subprocess.run(["sh", os.path.join(SP1, "driver-amix", "mkmod.sh"), exports, pay],
                       capture_output=True, text=True)
    open(os.path.join(work, "mkmod.out"), "w").write(r.stdout + r.stderr)
    if r.returncode or not os.path.exists(os.path.join(pay, "amx")):
        raise SystemExit("amx module build failed: see %s/mkmod.out" % work)
