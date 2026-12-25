"""drivers: the loader built against the image's kernel, every module
against the symbols it exports, and the files their installs need"""
import os, shutil, subprocess

SP1 = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
DLM = os.path.join(SP1, "dlm", "asv")
# module name -> its driver directory
MODULES = {"dp": "driver-dp", "nu": "driver-nu", "md": "driver-md", "tlk": "driver-tlk",
           "ub": "driver-ub", "snd": "driver-snd", "midi": "driver-midi",
           "ide": "driver-ide", "acsi": "driver-acsi", "ktt": "driver-ktt"}
# what driver-ub/install.sh reads (its cat line) and installs
UB_FILES = ("install.sh ub.init ub.default master.d-ub ub.c ub.h ub_io.c usb.c usb.h usb_defs.h "
            "usb_api.h hub.c hub.h ucd.c udd.c isp116x.c isp116x.h ubstor.c ubstor.h ubhid.c "
            "ubhid.h ubjoy.c ubjoy.h ubioc.h").split()


def sh(work, name, args, env=None):
    r = subprocess.run(["sh"] + args, capture_output=True, text=True, env=env)
    open(os.path.join(work, name + ".out"), "w").write(r.stdout + r.stderr)
    if r.returncode:
        raise SystemExit("drivers: %s failed: see %s/%s.out" % (name, work, name))


def settings(pay, usb_bus, kernel_ttram):
    open(os.path.join(pay, "usb_bus"), "w", newline="\n").write(usb_bus + "\n")
    open(os.path.join(pay, "kernel_ttram"), "w", newline="\n").write(kernel_ttram + "\n")


def run(img, work, log, usb_bus="", kernel_ttram="yes", prebuilt=""):
    """prebuilt: a release bundle's drivers directory (payload/ and exports):
    the loader and modules come out byte-identical whichever kernel the
    exports came from (they link on ASV at load time), so one serves all"""
    if usb_bus not in ("", "lightning", "netusbee"):
        raise SystemExit("drivers: usb_bus is lightning, netusbee or empty, not %r" % usb_bus)
    if kernel_ttram not in ("yes", "no"):
        raise SystemExit("drivers: kernel_ttram is yes or no, not %r" % kernel_ttram)
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True)
    if prebuilt:
        shutil.copytree(os.path.join(prebuilt, "payload"), pay)
        shutil.copy(os.path.join(prebuilt, "exports"), os.path.join(work, "exports"))
        settings(pay, usb_bus, kernel_ttram)
        log("loader + modules from %s" % prebuilt)
        return
    build(img.stand.read("unix"), work, pay, log)
    settings(pay, usb_bus, kernel_ttram)


def build(kernel, work, pay, log):
    """the loader and every module, with the cross-compiler, against kernel
    (a /stand/unix's bytes): payload in pay, the export list in work"""
    os.makedirs(os.path.join(pay, "dlm", "master.d"))
    unix = os.path.join(work, "unix")
    open(unix, "wb").write(kernel)
    sh(work, "dlm-build", [os.path.join(DLM, "build.sh")], env=dict(os.environ, ASV_KERNEL=unix))
    b = os.path.join(DLM, "build")
    for f in ("DLM.o", "spare.o", "mkksym", "modadmin", "install.sh"):
        shutil.copy(os.path.join(b, f), os.path.join(pay, "dlm"))
    for f in os.listdir(os.path.join(b, "master.d")):
        shutil.copy(os.path.join(b, "master.d", f), os.path.join(pay, "dlm", "master.d"))
    shutil.copy(os.path.join(DLM, "dlm.init"), os.path.join(pay, "dlm"))
    exports = os.path.join(work, "exports")
    shutil.copy(os.path.join(b, "exports"), exports)
    # the modules
    mod = os.path.join(pay, "mod.d"); os.makedirs(mod)
    sizes = []
    for m, d in MODULES.items():
        sh(work, "mkmod-" + m, [os.path.join(SP1, d, "mkmod.sh"), exports, mod])
        if not os.path.exists(os.path.join(mod, m)):
            raise SystemExit("drivers: module %s was not built: see %s/mkmod-%s.out" % (m, work, m))
        sizes.append("%s %d" % (m, os.path.getsize(os.path.join(mod, m))))
    # ub: its installer, with the loader's empty object as the kernel part
    # (the rows the module fills), and ubtool
    ub = os.path.join(SP1, "driver-ub")
    tool = os.path.join(ub, "ubtool")
    if not os.path.exists(tool):
        raise SystemExit("drivers: no driver-ub/ubtool (built for the release card)")
    os.makedirs(os.path.join(pay, "ub"))
    for f in UB_FILES:
        shutil.copy(os.path.join(ub, f), os.path.join(pay, "ub", f))
    shutil.copy(tool, os.path.join(pay, "ub", "ubtool"))
    shutil.copy(os.path.join(b, "spare.o"), os.path.join(pay, "ub", "ub.pc.o"))
    # ide, acsi: their empty drivers for the kernel (the rows the modules fill)
    for n in ("ide", "acsi"):
        os.makedirs(os.path.join(pay, n))
        shutil.copy(os.path.join(SP1, "driver-" + n, "master.d-" + n), os.path.join(pay, n))
        shutil.copy(os.path.join(b, "spare.o"), os.path.join(pay, n, n + ".o"))
    # ktt: its boot script
    shutil.copy(os.path.join(SP1, "driver-ktt", "ktt.init"), pay)
    # nu: bringing nu0 up by hand
    for f in ("nuup.sh", "strcf.nu"):
        shutil.copy(os.path.join(SP1, "driver-nu", f), pay)
    # mdstat (the cartridge's link and counters) and idestat (the IDE
    # drives and their slices), built static
    env = dict(os.environ)
    env.setdefault("ASV_CROSS", os.path.expanduser("~/opt/asv-cross"))
    env.setdefault("ASV_SYSROOT", os.path.join(env["ASV_CROSS"], "m68k-cbm-sysv4", "sysroot"))
    for tool, d in (("mdstat", "driver-md"), ("idestat", "driver-ide"), ("acsistat", "driver-acsi"),
                    ("vmeok", os.path.join("tools", "vmeok"))):
        src = os.path.join(SP1, d)
        r = subprocess.run([os.path.join(SP1, "rsync", "asv-static-cc"), "-O", "-I" + src, "-o",
                            os.path.join(pay, tool), os.path.join(src, tool + ".c")],
                           capture_output=True, text=True, env=env)
        open(os.path.join(work, tool + ".out"), "w").write(r.stdout + r.stderr)
        if r.returncode or not os.path.exists(os.path.join(pay, tool)):
            raise SystemExit("drivers: %s was not built: see %s/%s.out" % (tool, work, tool))
    log("loader + modules built (%s)" % ", ".join(sizes))
