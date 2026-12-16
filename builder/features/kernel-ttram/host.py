"""kernel-ttram: patch the kernels on the image from the host"""
import importlib.util, os, sys

SP1 = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
spec = importlib.util.spec_from_file_location("patch_ttram", os.path.join(SP1, "kernel", "patch-ttram.py"))
pt = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pt)


def _tmp(work, name, data):
    p = os.path.join(work, name)
    open(p, "wb").write(data)
    return p


def run(img, work, log, ttram_mb=256):
    mb = int(ttram_mb)
    # the objects the next relink links from
    k = _tmp(work, "KERNEL", img.root.read("/boot/KERNEL"))
    p = _tmp(work, "PLATFORM", img.root.read("/boot/PLATFORM"))
    try:
        pt.patch_kernel(k, k + ".new")
        img.root.write("/boot/KERNEL", open(k + ".new", "rb").read())
        log("/boot/KERNEL patched")
    except SystemExit as e:
        if "already patched" not in str(e):
            raise
        log("/boot/KERNEL: already patched")
    pt.patch_platform(p, p + ".new", mb)
    try:
        pt.patch_memsize_object(p + ".new", p + ".new")
        log("/boot/PLATFORM: the TT-RAM probe checks what it finds")
    except SystemExit as e:
        if "already patched" not in str(e):
            raise
    img.root.write("/boot/PLATFORM", open(p + ".new", "rb").read())
    log("/boot/PLATFORM: TT-RAM limit %d MB" % mb)
    # the kernels already linked: the one that boots and the loader's
    for name in ("unix", "mUNIX"):
        if name not in img.stand.ls():
            log("/stand/%s: not there, skipped" % name)
            continue
        u = _tmp(work, name, img.stand.read(name))
        done = 0
        # the page structures and the limit, then the probe's check: an
        # image an older patcher made has the first and not the second
        for what in (lambda a, b: pt.patch_linked(a, b, mb), pt.patch_memsize_linked):
            try:
                what(u, u + ".new")
                os.replace(u + ".new", u)
                done += 1
            except SystemExit as e:
                if "already patched" not in str(e):
                    raise
        if not done:
            log("/stand/%s: already patched" % name)
            continue
        img.stand.write(name, open(u, "rb").read())
        log("/stand/%s patched" % name)
