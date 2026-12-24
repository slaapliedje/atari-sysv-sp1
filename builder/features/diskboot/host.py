"""diskboot: the boot loader's ACSI and IDE code put into the image's boot
slice (sp1/bootdev/patch-loader.py); the kernel's built-in acsi and ide
drivers, rootof, rootdisk and ASVBOOT.PRG for the guest step, and
ASVBOOT.PRG next to the image (sp1/bootdev/build.sh)."""
import importlib.util, os, shutil

PAYLOAD = ("acsi.o", "master.d-acsi", "ide.o", "master.d-ide", "rootof", "rootdisk", "ASVBOOT.PRG")
FILES = PAYLOAD + ("ldacsi.bin", "ldacsi.map", "patch-loader.py")


def run(img, work, log, build="~/dev/asv/sp1/bootdev"):
    src = os.path.expanduser(build)
    missing = [f for f in FILES if not os.path.exists(os.path.join(src, f))]
    if missing:
        raise SystemExit("diskboot: %s not in %s (sh sp1/bootdev/build.sh)" % (", ".join(missing), src))
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True); os.makedirs(pay)
    for f in PAYLOAD:
        shutil.copy(os.path.join(src, f), pay)
    spec = importlib.util.spec_from_file_location("patch_loader", os.path.join(src, "patch-loader.py"))
    m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
    m.patch(img.path, src, log)
    # ASVBOOT first: an SD adapter goes by a name's first letters, and took
    # NEW-ASVBOOT.PRG for a network device (NE) at SCSI ID 0
    d, name = os.path.split(img.path)
    prg = os.path.join(d, "ASVBOOT-%s.PRG" % os.path.splitext(name)[0])
    shutil.copy(os.path.join(src, "ASVBOOT.PRG"), prg)
    log("diskboot: %s (for an IDE boot: a TOS AUTO folder or the desktop)" % prg)
