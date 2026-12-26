"""ircii: /opt/ircii from asv-ircii's build (mkpkg.sh stages it in
build/sysv4/stage/opt/ircii), as a tar the install unpacks"""
import io, os, shutil, tarfile, time

SP1 = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
XIRC = os.path.join(SP1, "xirc", "xirc")     # sp1/xirc/build.sh asv

SKIP = ("bin/ircbug",)          # needs a mail transport


def tree(dist):
    """(name in /opt/ircii, path) for every file; bin/irc is the program
    itself, not the link to the versioned copy, which is left out"""
    dist = os.path.expanduser(dist)
    if not os.path.isfile(os.path.join(dist, "bin", "irc")):
        raise SystemExit("ircii: no bin/irc in %s (asv-ircii: ./fetch.sh, then ./mkpkg.sh)" % dist)
    out = []
    for root, dirs, files in os.walk(dist):
        dirs.sort()
        for f in sorted(files):
            p = os.path.join(root, f)
            rel = os.path.relpath(p, dist).replace(os.sep, "/")
            if rel in SKIP or (rel.startswith("bin/irc-") and os.path.islink(os.path.join(dist, "bin", "irc"))):
                continue
            # a release bundle spells the help page ":" as "%3A" (mkbundle.py):
            # Windows cannot make a file of that name
            out.append((rel.replace("%3A", ":"), os.path.realpath(p)))
    return out


def run(img, work, log, dist="~/dev/asv-ircii/build/sysv4/stage/opt/ircii"):
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True); os.makedirs(pay)
    files = tree(dist)
    total = 0
    with tarfile.open(os.path.join(pay, "ircii.tar"), "w", format=tarfile.USTAR_FORMAT) as tf:
        for rel, p in files:
            data = open(p, "rb").read()
            ti = tarfile.TarInfo("ircii/" + rel)
            ti.size = len(data); ti.mtime = int(time.time())
            # by place, not by the PC's file system: on Windows every file
            # counts as executable, and ircII refuses to load such a script
            ti.mode = 0o755 if rel.split("/")[0] in ("bin", "libexec") else 0o644
            ti.uid = ti.gid = 2; ti.uname = ti.gname = "bin"
            tf.addfile(ti, io.BytesIO(data))
            total += len(data)
    log("ircii: %d files, %d KB, from %s" % (len(files), total >> 10, os.path.expanduser(dist)))
    if not os.path.isfile(XIRC):
        raise SystemExit("ircii: no %s (sh sp1/xirc/build.sh asv)" % XIRC)
    shutil.copy(XIRC, os.path.join(pay, "xirc"))
    log("ircii: xirc, its Motif window (%d KB)" % (os.path.getsize(XIRC) >> 10))
