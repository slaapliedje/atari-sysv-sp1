"""ssh: Dropbear's programs from its build tree, and a random seed made on
the PC for this image (ASV has no /dev/urandom)"""
import os, shutil

PROGS = ("dropbear", "dropbearkey", "dbclient", "scp")


def run(img, work, log, dropbear="~/dev/asv/dropbear/build/sysv4", port="22"):
    src = os.path.expanduser(dropbear)
    missing = [p for p in PROGS if not os.path.exists(os.path.join(src, p))]
    if missing:
        raise SystemExit("ssh: %s not built in %s (~/dev/asv/dropbear/build.sh)" % (", ".join(missing), src))
    if not port.isdigit():
        raise SystemExit("ssh: port must be a number")
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True); os.makedirs(pay)
    for p in PROGS:
        shutil.copy(os.path.join(src, p), pay)
    # dbrandom.c reads 32 bytes from DROPBEAR_URANDOM_DEV and writes fresh
    # output back each run; this is the first. One per image, never shared.
    with open(os.path.join(pay, "random-seed"), "wb") as f:
        f.write(os.urandom(64))
    with open(os.path.join(pay, "options"), "w", newline="\n") as f:
        f.write("port=%s\n" % port)
    log("ssh: %s from %s, a new random seed" % (" ".join(PROGS), src))
