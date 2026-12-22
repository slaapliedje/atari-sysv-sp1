"""manx: Manx's programs for Atari System V (its `make TARGET=sysv4`, or a
release's manx-N-sysv4-m68k.tar.gz unpacked) and a CA bundle"""
import os, shutil

NEEDED = ("manx", "manxtrust")
EXTRA = ("xmanx", "xmanxmail", "manxmail", "ufetch", "t425wipe", "S04t425wipe")
CA = "cacert.pem"
# where a Unix keeps the certificate authorities, when DIST has no cacert.pem
SYSTEM_CA = ("/etc/ssl/cert.pem", "/etc/ssl/certs/ca-certificates.crt",
             "/etc/pki/tls/certs/ca-bundle.crt", "/etc/ssl/ca-bundle.pem")


def find_ca(dist, given=""):
    """the CA bundle to install: the one named, DIST's, or this computer's"""
    for p in ([os.path.expanduser(given)] if given else []) + [os.path.join(dist, CA)] + list(SYSTEM_CA):
        if os.path.isfile(p) and b"BEGIN CERTIFICATE" in open(p, "rb").read(200000):
            return p
    raise SystemExit("manx: no certificate bundle (cacert.pem in %s, or set cafile=)" % dist)


def files(dist):
    """(name, path) of what DIST has for the image; S04t425wipe also from the source tree's tools/"""
    out = []
    for f in NEEDED + EXTRA:
        for p in (os.path.join(dist, f), os.path.join(dist, "..", "..", "tools", f)):
            if os.path.isfile(p):
                out.append((f, p)); break
        else:
            if f in NEEDED:
                raise SystemExit("manx: no %s in %s (Manx: make TARGET=sysv4, or unpack a release's "
                                 "manx-N-sysv4-m68k.tar.gz there)" % (f, dist))
    return out


def run(img, work, log, dist="~/dev/manx/build/rel-sysv4", cafile=""):
    dist = os.path.expanduser(dist)
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True); os.makedirs(pay)
    for f, p in files(dist):
        shutil.copy(p, os.path.join(pay, f))
        log("manx: %s (%d KB)" % (f, os.path.getsize(p) >> 10))
    ca = find_ca(dist, cafile)
    shutil.copy(ca, os.path.join(pay, CA))
    log("manx: certificate bundle %s (%d KB)" % (ca, os.path.getsize(ca) >> 10))
    return {"guest_seconds": 120}
