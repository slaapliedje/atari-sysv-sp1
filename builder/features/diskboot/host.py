"""diskboot: the boot loader's ACSI and IDE code put into the image's boot
slice (sp1/bootdev/patch-loader.py); the kernel's built-in acsi and ide
drivers, rootof, rootdisk and ASVBOOT.PRG for the guest step, and
ASVBOOT.PRG in the folder "IDE boot only" beside the image (sp1/bootdev/build.sh)."""
import importlib.util, os, shutil

PAYLOAD = ("acsi.o", "master.d-acsi", "ide.o", "master.d-ide", "rootof", "rootdisk", "ASVBOOT.PRG")
FILES = PAYLOAD + ("ldacsi.bin", "ldacsi.map", "patch-loader.py")

ABOUT = """ASVBOOT.PRG starts Atari System V from an IDE disk. You need it only if
that is where you put the system: a TT's ROM does not boot IDE by itself.

It is a TOS program. Put it in the AUTO folder of a TOS floppy or TOS
partition the TT starts from, or run it from the desktop.

A system on a SCSI disk, a BlueSCSI, a ZuluSCSI or an ACSI disk does not
need it. Do not copy it to a BlueSCSI's or ZuluSCSI's SD card.
"""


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
    # in a folder of its own: next to the image it got copied to an SD card
    # with it, and a BlueSCSI took NEW-ASVBOOT.PRG for a network device
    d = os.path.join(os.path.dirname(img.path), "IDE boot only")
    os.makedirs(d, exist_ok=True)
    shutil.copy(os.path.join(src, "ASVBOOT.PRG"), d)
    with open(os.path.join(d, "ABOUT.TXT"), "w", newline="\r\n") as f:
        f.write(ABOUT)
    log("diskboot: %s (only for a system on an IDE disk)" % os.path.join(d, "ASVBOOT.PRG"))
