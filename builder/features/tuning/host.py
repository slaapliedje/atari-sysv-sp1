"""tuning: byte patches to the kernels and the loader on the image, from the host"""
import importlib.util, os

SP1 = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
spec = importlib.util.spec_from_file_location("patch_tune", os.path.join(SP1, "kernel", "patch-tune.py"))
tune = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tune)


def _files(img, names, log):
    """(label, the patches that belong in it, read, write): the objects the
    kernel is linked from, and the kernels already linked"""
    out = []
    for obj in sorted(set(tune.OBJECTS[n] for n in names)):
        out.append(("/boot/" + obj, [n for n in names if tune.OBJECTS[n] == obj],
                    lambda o=obj: img.root.read("/boot/" + o),
                    lambda d, o=obj: img.root.write("/boot/" + o, d)))
    have = img.stand.ls()
    for name in ("unix", "mUNIX"):
        if name in have:
            out.append(("/stand/" + name, names, lambda n=name: img.stand.read(n),
                        lambda d, n=name: img.stand.write(n, d)))
        else:
            log("/stand/%s: not there, skipped" % name)
    return out


def run(img, work, log, ttram_first="yes", tty_buffer="512", loader_wait="5"):
    names = []
    if str(ttram_first) == "yes":
        names.append("ttram-first")
    if str(tty_buffer) == "512":
        names.append("ldterm-512")
    for label, mine, read, write in _files(img, names, log):
        d = read()
        done = []
        for name in mine:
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
    if str(loader_wait) != "20":
        with open(img.path, "r+b") as f:
            head = f.read(tune.LOADER_AREA)
            new, at, was = tune.loader_wait(head, int(loader_wait))
            f.seek(at)
            f.write(new[at:at + 1])
        log("loader: waits %s s for a key (was %d)" % (loader_wait, was))
