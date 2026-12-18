"""tuning: byte patches to the kernels on the image, from the host"""
import importlib.util, os

SP1 = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
spec = importlib.util.spec_from_file_location("patch_tune", os.path.join(SP1, "kernel", "patch-tune.py"))
tune = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tune)


def _kernels(img, log):
    """(label, read, write) of the kernel object and the linked kernels"""
    out = [("/boot/KERNEL", lambda: img.root.read("/boot/KERNEL"),
            lambda d: img.root.write("/boot/KERNEL", d))]
    have = img.stand.ls()
    for name in ("unix", "mUNIX"):
        if name in have:
            out.append(("/stand/" + name, lambda n=name: img.stand.read(n),
                        lambda d, n=name: img.stand.write(n, d)))
        else:
            log("/stand/%s: not there, skipped" % name)
    return out


def run(img, work, log, ttram_first="yes"):
    names = []
    if str(ttram_first) == "yes":
        names.append("ttram-first")
    for label, read, write in _kernels(img, log):
        d = read()
        done = []
        for name in names:
            try:
                d = tune.patch(d, name)
                done.append(name)
            except SystemExit as e:
                if "already patched" not in str(e):
                    raise
                log("%s: %s already in" % (label, name))
        if done:
            write(d)
            log("%s: %s" % (label, ", ".join(done)))
