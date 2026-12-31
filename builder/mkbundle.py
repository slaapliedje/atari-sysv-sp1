#!/usr/bin/env python3
"""mkbundle.py - the patcher's release bundle: the patcher, the sp1 files it
reads, every feature's prebuilt payload and Hatari, in one folder (and zip)
that builds images with nothing compiled on the user's computer.

    mkbundle.py --out DIR [--name NAME] [--hatari DIR] [--platform P] [--zip]
                [--kernel IMG]

Run on the development machine (it needs the cross-compiler, the release
directory and Dropbear's build). --hatari is a folder holding Hatari for
the target system (hatari, hatari.exe with its DLLs, or Hatari.app) and
nothing else; it lands in builder/bundle/hatari/. --kernel: the image whose
/stand/unix the drivers are checked against (the payload is the same for
every kernel; see features/drivers/host.py).

Not in the bundle: the TOS ROM, the base image, and AMIX 2.1's libraries
(Commodore's: the amx step fetches AMIX's core package from pkg.amigaux.org
and makes amx.tar on the user's computer).
"""
import argparse, hashlib, importlib.util, json, os, re, shutil, struct, subprocess, sys, time, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
SP1 = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import asvlib                                    # noqa: E402

REL = os.path.expanduser("~/dev/asv-release")
DROPBEAR = os.path.expanduser("~/dev/asv/dropbear")
GAMES = os.path.expanduser("~/dev/asv-games")
GAMES_DIST = os.path.join(GAMES, "dist")
MANX_DIST = os.path.expanduser("~/dev/manx/build/rel-sysv4")
IRCII_DIST = os.path.expanduser("~/dev/asv-ircii/build/sysv4/stage/opt/ircii")
VANILLA = os.path.expanduser("~/dev/asv/dl/vanilla-2026-12/asv-vanilla-runtime.img")

# sp1 files the host steps read while building (with a bundle)
SP1_FILES = ["LICENSE", "tools/ufs.py", "release/bfs.py", "release/rwhod.init", "release/xdm.sh",
             "release/console.sh", "kernel/patch-ttram.py", "kernel/patch-tune.py", "dhcpc/dhcpc.init", "dhcpc/install.sh", "tools/ttntp/usa.zic", "tools/ttntp/S99ttntp",
             "amix/apkg-pkgadd", "amix/apkg-pkgrm", "amix/apkg-setup.sh", "amix/amixify.c",
             "xserver-r6/jwm/system.jwmrc", "amix/amxtar.py", "amix/amixify.py", "xirc/xirc"]
BUILDER_FILES = ["asvbuild.py", "asvgui.py", "asvinspect.py", "asvlib.py", "asvlive.py", "asvremote.py", "asvrun.py", "guestrun.py", "launch.py", "README.md"]
X11_FILES = ("Xatw", "Xnova", "Xcd2", "wmchooser", "atwconf", "ttpanel", "jwm", "usbconf", "xmatrix", "ttlogout", "xfuji")
# old test copies in the release xtrees.cpio, left out of the bundle's (the
# tree keeps Xatw and ttpanel: install.sh checks for Xatw before it copies
# the payload's over them)
XTREES_SKIP = {"x11r6/bin/" + f for f in ("Xatw.acc", "Xatw.new", "Xatw.pre-bib", "Xatw.pre-vt",
                                          "Xatw.vt1", "ttpanel.old", "ttpanel.old2", "xterm.dupecho")} | \
              {"openwin/bin/olvwm.pre-panel"}
LICENSES = {
    "sp1.txt": os.path.join(SP1, "LICENSE"),
    "dlm.txt": os.path.join(SP1, "dlm", "upstream", "LICENSE"),
    "driver-nu.txt": os.path.join(SP1, "driver-nu", "LICENSE.ashnazag"),
    "dropbear.txt": os.path.join(DROPBEAR, "LICENSE.dropbear"),
    "rsync.txt": os.path.join(SP1, "rsync", "work", "rsync-3.4.1", "COPYING"),
    "bash.txt": os.path.join(SP1, "bash", "work", "bash-5.2.37", "COPYING"),
    "x11r6.3.txt": os.path.expanduser("~/dev/asv/x11r63/xc/LABEL"),
    "x11r6.3-amix.txt": os.path.expanduser("~/dev/asv/x11r63/x11r6.3-amix/LICENSE"),
    "xview-openlook.txt": os.path.expanduser("~/dev/asv/xview/xview-3.2p1.4/LEGAL_NOTICE"),
    "olvwm.txt": os.path.expanduser("~/dev/asv/xview/xview-3.2p1.4/clients/olvwm-4.1/LEGAL_NOTICE"),
    "jwm.txt": os.path.expanduser("~/dev/asv/jwm/src/jwm-2.4.6/LICENSE"),
    "nethack.txt": os.path.join(GAMES, "upstream", "nethack", "dat", "license"),
    "ttycity.txt": os.path.join(GAMES, "upstream", "ttycity", "LICENSE"),
    "vtcity.txt": os.path.join(GAMES, "upstream", "vtcity", "LICENSE"),
    "bsdgames.txt": os.path.join(GAMES, "upstream", "bsdgames", "COPYING"),
}


def feature_module(name):
    spec = importlib.util.spec_from_file_location("feat_" + name, os.path.join(HERE, "features", name, "host.py"))
    m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
    return m


def hatari_tag(path):
    """the fork's release the Hatari archive is from, by its name"""
    m = re.search(r"asv-\d{4}-\d\d-\d\d", os.path.basename(path.rstrip("/")))
    if not m:
        raise SystemExit("mkbundle: which release is %s? (asv-YYYY-MM-DD in its name)" % path)
    return m.group(0)


def git_rev(path):
    r = subprocess.run(["git", "-C", path, "describe", "--always", "--dirty"], capture_output=True, text=True)
    return r.stdout.strip() or "?"


def filter_newc(src, dst, skip):
    """copy an SVR4 newc cpio archive record by record without the names in
    skip (owners, modes and times kept as they are)"""
    data = open(src, "rb").read(); out = bytearray(); i = 0; dropped = []
    pad = lambda n: (4 - n % 4) % 4
    while True:
        hdr = data[i:i + 110]
        if hdr[:6] != b"070701":
            raise SystemExit("%s: not newc at offset %d" % (src, i))
        size = int(hdr[54:62], 16); nlen = int(hdr[94:102], 16)
        name = data[i + 110:i + 110 + nlen - 1].decode("latin1")
        end = i + 110 + nlen; end += pad(110 + nlen)
        end += size; end += pad(size)
        if name in skip:
            dropped.append(name)
        else:
            out += data[i:end]
        i = end
        if name == "TRAILER!!!":
            break
    out += b"\0" * ((512 - len(out) % 512) % 512)
    open(dst, "wb").write(out)
    return dropped


def unpack_hatari(src, dest, work):
    """a folder copied as it is; a .tar.gz or .zip unpacked (unzip keeps a
    Mac app's symlinks and modes, Python's zipfile does not) and its single
    top folder dropped"""
    if os.path.isdir(src):
        shutil.copytree(src, dest, symlinks=True); return
    tmp = os.path.join(work, "unpack-" + os.path.basename(dest)); os.makedirs(tmp)
    if src.endswith((".tar.gz", ".tgz")):
        import tarfile
        with tarfile.open(src) as t:
            t.extractall(tmp)
    elif src.endswith(".zip"):
        if shutil.which("unzip"):
            subprocess.run(["unzip", "-q", src, "-d", tmp], check=True)
        else:
            zipfile.ZipFile(src).extractall(tmp)
    else:
        raise SystemExit("%s: a folder, .tar.gz or .zip" % src)
    top = os.listdir(tmp)                   # (a lone Mac app is kept whole)
    root = (os.path.join(tmp, top[0]) if len(top) == 1 and os.path.isdir(os.path.join(tmp, top[0]))
            and not top[0].endswith(".app") else tmp)
    shutil.copytree(root, dest, symlinks=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--out", required=True, help="folder to make the bundle in")
    ap.add_argument("--name", default="asv-patcher-" + time.strftime("%Y-%m-%d"))
    ap.add_argument("--platform", default="", help="e.g. linux-x86_64, windows-x86_64, macos (in the zip's name)")
    ap.add_argument("--hatari", help="Hatari for the target system: a folder, or the fork's release "
                    "archive (.tar.gz or .zip, its top folder dropped)")
    ap.add_argument("--kernel", default=VANILLA, help="image whose kernel the drivers are built against")
    ap.add_argument("--frontend", help="the frozen ASV Patcher program for the target system "
                    "(freeze.sh's output folder, or CI's archive of it): put at the top of the "
                    "bundle in place of the script launchers")
    ap.add_argument("--zip", action="store_true", help="also make NAME[-PLATFORM].zip beside the folder")
    a = ap.parse_args()

    top = os.path.join(a.out, a.name)
    if os.path.exists(top):
        shutil.rmtree(top)
    bld = os.path.join(top, "builder"); B = os.path.join(bld, "bundle")
    work = os.path.join(a.out, a.name + ".work")
    shutil.rmtree(work, ignore_errors=True); os.makedirs(work)
    log = lambda *m: print(time.strftime("%H:%M:%S"), *m)

    # the patcher and the sp1 files it reads
    for f in BUILDER_FILES:
        os.makedirs(bld, exist_ok=True); shutil.copy2(os.path.join(HERE, f), bld)
    shutil.copytree(os.path.join(HERE, "guest"), os.path.join(bld, "guest"))
    if os.path.isdir(os.path.join(HERE, "man")):       # the manual pages for the system
        shutil.copytree(os.path.join(HERE, "man"), os.path.join(bld, "man"))
    if os.path.isfile(os.path.join(HERE, "FEATURES.md")):
        shutil.copy(os.path.join(HERE, "FEATURES.md"), os.path.join(bld, "FEATURES.md"))
    shutil.copytree(os.path.join(HERE, "features"), os.path.join(bld, "features"),
                    ignore=shutil.ignore_patterns("__pycache__", "*.pyc"))
    for f in SP1_FILES + ["xserver-r6/xdm/" + f for f in feature_module("x11").XDM_FILES]:
        d = os.path.join(top, f); os.makedirs(os.path.dirname(d), exist_ok=True); shutil.copy2(os.path.join(SP1, f), d)

    # drivers: built once (any kernel gives the same payload)
    img = asvlib.Image(a.kernel)
    dw = os.path.join(work, "drivers"); os.makedirs(dw)
    feature_module("drivers").build(img.stand.read("unix"), dw, os.path.join(B, "drivers", "payload"), log)
    shutil.copy(os.path.join(dw, "exports"), os.path.join(B, "drivers", "exports"))
    # amx: its module against those exports (it reads ../drivers/exports)
    aw = os.path.join(work, "amx"); os.makedirs(aw)
    os.makedirs(os.path.join(B, "amx"))
    feature_module("amx").build_module(aw, os.path.join(B, "amx"))
    # net and apkg: their static programs
    os.makedirs(os.path.join(B, "net"))
    feature_module("net").build_dhcpc(work, os.path.join(B, "net", "dhcpc"))
    os.makedirs(os.path.join(B, "apkg"))
    feature_module("apkg").build_amixify(work, os.path.join(B, "apkg", "amixify"))
    apkg_opts = json.load(open(os.path.join(HERE, "features", "apkg", "feature.json")))["options"]
    for k in ("apkg", "apkgeng"):
        shutil.copy(os.path.join(REL, "dl", "apkg", apkg_opts[k]), os.path.join(B, "apkg"))
    # pcfs: sp1/driver-pcfs/build.sh's kernel object and mount command
    os.makedirs(os.path.join(B, "pcfs"))
    for f in feature_module("pcfs").FILES:
        shutil.copy(os.path.join(SP1, "driver-pcfs", f), os.path.join(B, "pcfs", f))
    # diskboot: sp1/bootdev/build.sh's loader code, built-in acsi and ide
    # drivers, rootof, rootdisk, ASVBOOT.PRG
    os.makedirs(os.path.join(B, "diskboot"))
    for f in feature_module("diskboot").FILES:
        shutil.copy(os.path.join(SP1, "bootdev", f), os.path.join(B, "diskboot", f))
    # clock: ttntp, static like rsync (sp1/tools/ttntp/README.md)
    os.makedirs(os.path.join(B, "clock"))
    shutil.copy(os.path.join(SP1, "tools", "ttntp", "ttntp"), os.path.join(B, "clock", "ttntp"))
    # tosrun: sp1/tosrun/build.sh gem's TOS and GEM program runners, and the
    # Bitstream outlines of the X11R6.3 sources with their notice
    tr = feature_module("tosrun")
    os.makedirs(os.path.join(B, "tosrun", "Speedo"))
    for f in tr.PROGS:
        shutil.copy(os.path.join(SP1, "tosrun", f), os.path.join(B, "tosrun", f))
    spd = os.path.join(SP1, "xserver-r6", "work", "xc", "fonts", "scaled", "Speedo")
    for f in tr.font_files(spd):
        shutil.copy(os.path.join(spd, f), os.path.join(B, "tosrun", "Speedo", f))
    # tmod: sp1/tmod/build.sh's static MOD player
    os.makedirs(os.path.join(B, "tmod"))
    shutil.copy(os.path.join(SP1, "tmod", "tmod"), os.path.join(B, "tmod", "tmod"))
    # bash: sp1/bash/build.sh's static program and its formatted manual
    os.makedirs(os.path.join(B, "bash"))
    for f in ("bash", "bash.cat1"):
        shutil.copy(os.path.join(SP1, "bash", "work", f), os.path.join(B, "bash", f))
    # rsync: sp1/rsync/build.sh's static program
    os.makedirs(os.path.join(B, "rsync"))
    shutil.copy(os.path.join(SP1, "rsync", "work", "rsync"), os.path.join(B, "rsync", "rsync"))
    # games: asv-games' packages (the newest of each)
    gm = feature_module("games")
    os.makedirs(os.path.join(B, "games", "pkgs"))
    for opt in gm.SETS.values():
        for start, name in opt:
            shutil.copy(gm.newest(GAMES_DIST, start), os.path.join(B, "games", "pkgs"))
    # manx: its programs for Atari System V and a CA bundle beside them
    mx = feature_module("manx")
    os.makedirs(os.path.join(B, "manx", "bin"))
    for f, src in mx.files(MANX_DIST):
        shutil.copy(src, os.path.join(B, "manx", "bin", f))
    shutil.copy(mx.find_ca(MANX_DIST), os.path.join(B, "manx", "bin", mx.CA))
    # ircii: asv-ircii's staged /opt/ircii (its files, not the versioned links)
    for rel, src in feature_module("ircii").tree(IRCII_DIST):
        # ircII has a help page named ":", which Windows cannot unpack; the
        # feature's host.py turns the name back
        dst = os.path.join(B, "ircii", *rel.replace(":", "%3A").split("/"))
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copy(src, dst)
    # ssh: Dropbear's build
    os.makedirs(os.path.join(B, "ssh"))
    for p in feature_module("ssh").PROGS:
        shutil.copy(os.path.join(DROPBEAR, "build", "sysv4", p), os.path.join(B, "ssh"))
    # x11: the release directory's, the trees without the old test copies
    os.makedirs(os.path.join(B, "x11"))
    for f in X11_FILES:
        shutil.copy(os.path.join(REL, f), os.path.join(B, "x11"))
    dropped = filter_newc(os.path.join(REL, "xtrees.cpio"), os.path.join(B, "x11", "xtrees.cpio"), XTREES_SKIP)
    log("xtrees.cpio: left out", len(dropped), "old copies")
    # Hatari
    if a.hatari:
        unpack_hatari(a.hatari, os.path.join(B, "hatari"), work)

    # licences
    L = os.path.join(top, "LICENSES"); os.makedirs(L)
    for name, src in LICENSES.items():
        shutil.copy(src, os.path.join(L, name))
    if a.hatari:
        open(os.path.join(L, "hatari.txt"), "w").write(
            "Hatari is GPL version 2 (gpl.txt). The bundle's is sp1's fork, source at\n"
            "https://github.com/slaapliedje/hatari (release %s).\n" % hatari_tag(a.hatari))
        shutil.copy(os.path.expanduser("~/dev/hatari-tt/gpl.txt"), os.path.join(L, "gpl.txt"))

    # every path a feature.json's "bundle" names is there (a path relative
    # to bundle/FEATURE; a wrong one shows only in the user's build)
    for f in sorted(os.listdir(os.path.join(HERE, "features"))):
        fj = os.path.join(HERE, "features", f, "feature.json")
        if os.path.isfile(fj):
            for opt, rel in json.load(open(fj)).get("bundle", {}).items():
                if not os.path.exists(os.path.join(B, f, rel)):
                    raise SystemExit("mkbundle: %s's %s: no bundle/%s/%s" % (f, opt, f, rel))
    # an option whose folder holds a program the feature insists on
    feature_module("ircii").tree(os.path.join(B, "ircii"))

    # no name Windows cannot make: its Explorer stops unpacking at the first
    for root, dirs, names in os.walk(top):
        for n in dirs + names:
            if re.search(r'[<>:"\\|?*\x00-\x1f]|[. ]$', n) or \
               re.match(r'(?i)(con|prn|aux|nul|com\d|lpt\d)(\.|$)', n):
                raise SystemExit("mkbundle: Windows cannot unpack a file named %r (in %s)" % (n, root))
        low = [n.lower() for n in dirs + names]
        if len(set(low)) != len(low):
            raise SystemExit("mkbundle: names in %s differ in case only" % root)

    # the manifest: versions and checksums of everything prebuilt
    files = {}
    for root, _, names in os.walk(B):
        for n in names:
            p = os.path.join(root, n)
            files[os.path.relpath(p, B).replace(os.sep, "/")] = hashlib.sha256(open(p, "rb").read()).hexdigest()
    m = {"name": a.name, "platform": a.platform, "made": time.strftime("%Y-%m-%d %H:%M"),
         "sp1": git_rev(SP1), "dropbear": git_rev(DROPBEAR), "asv-games": git_rev(GAMES), "hatari": (os.path.basename(a.hatari) if os.path.isfile(a.hatari)   # a release archive says which
                    else hatari_tag(a.hatari)) if a.hatari else None,
         "drivers_kernel": os.path.basename(a.kernel), "files": dict(sorted(files.items()))}
    json.dump(m, open(os.path.join(B, "MANIFEST.json"), "w"), indent=1)
    shutil.copy(os.path.join(HERE, "BUNDLE-README.txt"), os.path.join(top, "README.txt"))
    if a.frontend:
        # the frozen program: "ASV Patcher.app" on a Mac, else the program and its
        # _internal folder, at the top of the bundle
        fe = os.path.join(work, "frontend")
        unpack_hatari(a.frontend, fe, work)
        if os.path.isdir(os.path.join(fe, "ASV Patcher.app")):
            shutil.copytree(os.path.join(fe, "ASV Patcher.app"), os.path.join(top, "ASV Patcher.app"), symlinks=True)
        else:
            src = os.path.join(fe, "ASV Patcher") if os.path.isdir(os.path.join(fe, "ASV Patcher", "_internal")) else fe
            for n in os.listdir(src):
                (shutil.copytree if os.path.isdir(os.path.join(src, n)) else shutil.copy2)(
                    os.path.join(src, n), os.path.join(top, n), **({"symlinks": True} if os.path.isdir(os.path.join(src, n)) else {}))
        if not any(os.path.exists(os.path.join(top, n)) for n in ("ASV Patcher", "ASV Patcher.exe", "ASV Patcher.app")):
            raise SystemExit("--frontend: no ASV Patcher program in " + a.frontend)
        log("frontend:", ", ".join(n for n in ("ASV Patcher", "ASV Patcher.exe", "ASV Patcher.app") if os.path.exists(os.path.join(top, n))))
    plat = (a.platform or "").lower()
    pick = (["ASV Patcher.bat"] if plat.startswith("win") else
            ["ASV Patcher.command"] if plat.startswith(("mac", "darwin")) else
            ["asv-patcher.sh"] if plat.startswith("linux") else
            sorted(os.listdir(os.path.join(HERE, "launchers"))))
    for n in ([] if a.frontend else pick):     # the script launchers, without a frozen program
        shutil.copy2(os.path.join(HERE, "launchers", n), os.path.join(top, n))
    shutil.rmtree(work)
    log("bundle:", top, "(%d prebuilt files)" % len(files))

    if a.zip:
        z = os.path.join(a.out, a.name + ("-" + a.platform if a.platform else "") + ".zip")
        with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
            for root, dirs, names in os.walk(top):
                dirs.sort()
                links = [d for d in dirs if os.path.islink(os.path.join(root, d))]
                dirs[:] = [d for d in dirs if d not in links]   # a link to a folder: stored, not walked
                for n in sorted(names + links):
                    p = os.path.join(root, n)
                    arc = os.path.relpath(p, a.out).replace(os.sep, "/")
                    if os.path.islink(p):       # stored as a link, as unzip and Finder expect
                        zi = zipfile.ZipInfo(arc); zi.create_system = 3
                        zi.external_attr = (0o120777 << 16)
                        zf.writestr(zi, os.readlink(p)); continue
                    zi = zipfile.ZipInfo.from_file(p, arc)
                    zi.compress_type = zipfile.ZIP_DEFLATED
                    with open(p, "rb") as fh:
                        zf.writestr(zi, fh.read())
        log("zip:", z, "%d MB" % (os.path.getsize(z) >> 20))


if __name__ == "__main__":
    main()
