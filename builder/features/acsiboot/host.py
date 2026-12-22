"""acsiboot: the boot loader's ACSI code put into the image's boot slice
(sp1/bootdev/patch-loader.py), and the kernel's built-in acsi driver,
rootof and rootdisk for the guest step (sp1/bootdev/build.sh)."""
import importlib.util, os, shutil

PAYLOAD = ("acsi.o", "master.d-acsi", "rootof", "rootdisk")
FILES = PAYLOAD + ("ldacsi.bin", "ldacsi.map", "patch-loader.py")


def run(img, work, log, build="~/dev/asv/sp1/bootdev"):
    src = os.path.expanduser(build)
    missing = [f for f in FILES if not os.path.exists(os.path.join(src, f))]
    if missing:
        raise SystemExit("acsiboot: %s not in %s (sh sp1/bootdev/build.sh)" % (", ".join(missing), src))
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True); os.makedirs(pay)
    for f in PAYLOAD:
        shutil.copy(os.path.join(src, f), pay)
    spec = importlib.util.spec_from_file_location("patch_loader", os.path.join(src, "patch-loader.py"))
    m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
    m.patch(img.path, src, log)
