"""apkg: the two packages, the hooks, and amixify built static on the PC"""
import os, shutil, subprocess

SP1 = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
AMIX = os.path.join(SP1, "amix")
CC = os.path.join(SP1, "rsync", "asv-static-cc")


def run(img, work, log, pkgdir="~/dev/asv-release/dl/apkg", apkg="APKG-0.3.18.pkg", apkgeng="APKGENG-1.12.10.pkg", amix_base_stub="yes", amixify=""):
    pkgdir = os.path.expanduser(pkgdir)
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True); os.makedirs(pay)
    for f in (apkg, apkgeng):
        src = os.path.join(pkgdir, f)
        if not os.path.exists(src):
            raise SystemExit("apkg: %s is missing (pkg.amigaux.org/1.1/pkgs/base/)" % src)
        shutil.copy(src, pay)
    for f in ("apkg-pkgadd", "apkg-pkgrm", "apkg-setup.sh", "amixify.c"):
        shutil.copy(os.path.join(AMIX, f), pay)
    if amixify:                         # a release bundle's, built static
        shutil.copy(amixify, os.path.join(pay, "amixify"))
    else:
        build_amixify(work, os.path.join(pay, "amixify"))
    open(os.path.join(pay, "names"), "w", newline="\n").write("%s %s\n" % (apkgeng, apkg))
    shutil.copy(os.path.join(os.path.dirname(os.path.abspath(__file__)), "apkg.allow"), pay)
    open(os.path.join(pay, "options"), "w", newline="\n").write("amix_base_stub=%s\n" % amix_base_stub)
    log("apkg payload: %s, %s, the hooks, amixify" % (apkgeng, apkg))


def build_amixify(work, out):
    env = dict(os.environ)
    env.setdefault("ASV_CROSS", os.path.expanduser("~/opt/asv-cross"))
    env.setdefault("ASV_SYSROOT", os.path.join(env["ASV_CROSS"], "m68k-cbm-sysv4", "sysroot"))
    r = subprocess.run([CC, "-O", "-o", out, os.path.join(AMIX, "amixify.c")],
                       capture_output=True, text=True, env=env)
    open(os.path.join(work, "cc.out"), "w").write(r.stdout + r.stderr)
    if r.returncode:
        raise SystemExit("apkg: amixify build failed, see %s/cc.out" % work)
