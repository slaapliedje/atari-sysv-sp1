#!/usr/bin/env python3
"""asvbuild.py - build an Atari System V disk image from a base image and
the features you pick (the sp1 patcher).

    asvbuild.py --list
    asvbuild.py --base BASE.img --out HD0.img --features kernel-ttram[,...]
                [--set kernel-ttram.ttram_mb=128] [--work DIR]
    asvbuild.py --base BASE.img --card zuluscsi --out /media/SDCARD \
                --wifi-ssid NAME --features ...

With --card (zuluscsi or bluescsi), --out is the SD card (or a folder to
copy onto one): the image goes there as HD0.bin (SCSI ID 0), with an
empty NE4.img (the adapter's DaynaPORT at SCSI ID 4) when the net feature
is picked, and the adapter's .ini with the WiFi name and password
(--wifi-password, or the ASV_WIFI_PASSWORD environment variable).

A feature is a directory under features/ with feature.json (title,
description, requires, options), an optional host.py (run(img, work,
log, **options): patches the image from the host through asvlib) and
an install script that runs inside ASV under Hatari.

With a release bundle (bundle/ beside this script, made by mkbundle.py)
nothing is compiled: a feature.json's "bundle" map points options at the
bundle's prebuilt files, and Hatari comes from bundle/hatari/.
"""
import argparse, gc, json, os, re, shutil, signal, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import asvlib                                    # noqa: E402

FEATURES = os.path.join(HERE, "features")
BUNDLE = os.path.join(HERE, "bundle")


def bundle_dir():
    """the release bundle beside this script, or None (a development tree)"""
    return BUNDLE if os.path.isfile(os.path.join(BUNDLE, "MANIFEST.json")) else None


def default_hatari():
    b = bundle_dir()
    if b:
        for name in ("hatari.exe", "hatari", os.path.join("Hatari.app", "Contents", "MacOS", "Hatari")):
            p = os.path.join(b, "hatari", name)
            if os.path.isfile(p):
                if os.name == "posix" and not os.access(p, os.X_OK):
                    os.chmod(p, 0o755)      # unpacked by a tool that drops the mode bits
                if sys.platform == "darwin":
                    # a downloaded zip's files carry the quarantine mark, and
                    # macOS refuses to start the unsigned Hatari from a script
                    subprocess.run(["xattr", "-dr", "com.apple.quarantine", os.path.join(b, "hatari")],
                                   capture_output=True)
                return p
    # the fork's current tree first: the older one loses a disk's last block when
    # stopped, and a new data disk then gets a full check at its first boot
    for p in ("~/dev/hatari-lines/build/src/hatari", "~/dev/hatari-tt/build/src/hatari"):
        if os.path.isfile(os.path.expanduser(p)):
            break
    return os.path.expanduser(p)


def secret_env(feature, option):
    """the environment variable that carries a feature's secret option"""
    return "ASV_SECRET_%s_%s" % (feature.replace("-", "_").upper(), option.upper())


def other_kernel(img):
    """why this image's kernel is not the one the features are made for
    (None when it is): the kernel patches, the modules and the X unpacking
    all assume the stock 1.1-06 system or an image this patcher built"""
    import importlib.util
    spec = importlib.util.spec_from_file_location(
        "patch_ttram", os.path.join(os.path.dirname(HERE), "kernel", "patch-ttram.py"))
    pt = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(pt)
    try:
        d = bytearray(img.root.read("/boot/PLATFORM"))
        m = pt.symbol(d, "memsize")
        if m is None:
            return "/boot/PLATFORM has no memsize"
        pt._memsize_state(d, pt.text_and_relocs(d, ".text")[0] + m, "/boot/PLATFORM")
    except SystemExit as e:
        return str(e)
    except Exception as e:
        return "/boot/PLATFORM could not be read: %s" % e
    return None


def load_features(bundle=None):
    """feature.json for every feature; with a bundle, the options its
    "bundle" map names default to the bundle's prebuilt files"""
    bundle = bundle_dir() if bundle is None else bundle
    out = {}
    for name in sorted(os.listdir(FEATURES)):
        f = os.path.join(FEATURES, name, "feature.json")
        if os.path.exists(f):
            out[name] = d = json.load(open(f))
            d["dir"] = os.path.join(FEATURES, name)
            if bundle:
                for opt, rel in d.get("bundle", {}).items():
                    d["options"][opt] = os.path.normpath(os.path.join(bundle, name, rel))
    return out


def resolve(features, picked):
    """the picked features and what they require, in dependency order"""
    order = []
    def add(n, chain=()):
        if n in order:
            return
        if n not in features:
            sys.exit("no such feature: %s" % n)
        if n in chain:
            sys.exit("feature dependency loop: %s" % " -> ".join(chain + (n,)))
        for r in features[n].get("requires", []):
            add(r, chain + (n,))
        order.append(n)
    for n in picked:
        add(n)
    return order



def untar(path):
    """If the unpacked base is a tar archive (asv-richard.tar.lz and the
    like), put the disk image in it - its biggest file - in the archive's
    place. Returns a line for the log, or None when it is no tar."""
    import tarfile
    with open(path, "rb") as f:
        f.seek(257)
        if f.read(5) != b"ustar":
            return None
    with tarfile.open(path) as t:
        files = [m for m in t if m.isfile()]
        if not files:
            sys.exit("%s: a tar archive with no files in it" % path)
        m = max(files, key=lambda x: x.size)
        if m.size < (16 << 20):
            sys.exit("%s: a tar archive, but nothing in it is big enough to be a disk image" % path)
        with t.extractfile(m) as src, open(path + ".img", "wb") as dst:
            shutil.copyfileobj(src, dst, 1 << 20)
    os.replace(path + ".img", path)
    return "the base is a tar archive: using %s from it (%d MB)" % (m.name, m.size >> 20)


def lunzip(src, dst):
    """Unpack an lzip file (osarchive's .img.lz) with Python's lzma module, so a
    user needs no lzip program. Member = 'LZIP', version, dict-size byte, a raw
    LZMA1 stream (lc=3 lp=0 pb=2) and a trailer: CRC32, data size, member size."""
    import lzma, struct, zlib
    data = open(src, "rb").read()
    pos = members = total = 0
    with open(dst, "wb") as o:
        while pos < len(data):
            if data[pos:pos + 4] != b"LZIP":
                if not data[pos:].strip(b"\0"):
                    break
                sys.exit("%s: not an lzip file at byte %d" % (src, pos))
            dsb = data[pos + 5]
            ds = 1 << (dsb & 0x1f); ds -= (ds // 16) * ((dsb >> 5) & 7)
            dec = lzma.LZMADecompressor(format=lzma.FORMAT_RAW, filters=[
                {"id": lzma.FILTER_LZMA1, "dict_size": ds, "lc": 3, "lp": 0, "pb": 2}])
            crc = size = 0
            chunk = dec.decompress(data[pos + 6:], 1 << 22)
            while True:
                o.write(chunk); crc = zlib.crc32(chunk, crc); size += len(chunk)
                if dec.eof:
                    break
                chunk = dec.decompress(b"", 1 << 22)
            p = len(data) - len(dec.unused_data)
            tcrc, tsize, msize = struct.unpack("<IQQ", data[p:p + 20])
            if tcrc != crc or tsize != size:
                sys.exit("%s: member %d is damaged (CRC or size mismatch)" % (src, members))
            pos += msize; members += 1; total += size
    return "%s: %d bytes from %d lzip member(s), CRC OK" % (dst, total, members)

CARD_INI = {"zuluscsi": "zuluscsi.ini", "bluescsi": "bluescsi.ini"}


def ini_quote(v):
    return '"%s"' % v           # the adapters' minIni strips only the outer quotes


def write_card_ini(path, card, ssid, password, log):
    """the adapter's .ini: a new one, or WiFiSSID/WiFiPassword set in the
    [SCSI] section of the one already on the card (its other settings kept)"""
    if '"' in ssid + password:
        log("card: WARNING: the WiFi name or password has a double quote (\"); the adapter "
            "may read it wrongly. Check %s if the network does not come up." % os.path.basename(path))
    want = {}
    if ssid:
        want["WiFiSSID"] = ini_quote(ssid)
    if password:
        want["WiFiPassword"] = ini_quote(password)
    if not os.path.exists(path):
        name = {"zuluscsi": "ZuluSCSI", "bluescsi": "BlueSCSI"}[card]
        lines = ["# %s - %s settings for Atari System V, written by the ASV patcher." % (os.path.basename(path), name),
                 "# HD0.bin is the system disk (SCSI ID 0); NE4.img makes the network",
                 "# device (DaynaPORT, WiFi, 2.4 GHz networks only) appear at SCSI ID 4.",
                 "[SCSI]"]
        lines += ["%s = %s" % kv for kv in want.items()] or ['#WiFiSSID = "your network name"',
                                                             '#WiFiPassword = "your network password"']
        open(path, "w", newline="\r\n").write("\n".join(lines) + "\n")
        log("card:", os.path.basename(path), "written" + (" with the WiFi network" if ssid else " (no WiFi network given)"))
        return
    if not want:
        log("card:", os.path.basename(path), "already there, left as it is")
        return
    lines = open(path, encoding="utf-8", errors="replace").read().splitlines()
    sect, start, end = None, None, len(lines)
    for i, l in enumerate(lines):
        m = re.match(r"\s*\[([^\]]+)\]", l)
        if m:
            if sect == "scsi" and end == len(lines):
                end = i
            sect = m.group(1).strip().lower()
            if sect == "scsi" and start is None:
                start = i
    if start is None:
        lines += ["[SCSI]"]; start = len(lines) - 1; end = len(lines)
    while end - 1 > start and not lines[end - 1].strip():
        end -= 1                # new keys go before the section's trailing blank lines
    for k, v in want.items():
        for i in range(start + 1, end):
            if re.match(r"\s*%s\s*=" % k, lines[i], re.I):
                lines[i] = "%s = %s" % (k, v); break
        else:
            lines.insert(end, "%s = %s" % (k, v)); end += 1
    open(path, "w", newline="\r\n").write("\n".join(lines) + "\n")
    log("card:", os.path.basename(path), "already there; WiFi network set, its other settings kept")


ADAPTER_KINDS = {"hd": "hard disk", "cd": "CD-ROM", "fd": "floppy", "mo": "MO disk",
                 "re": "removable disk", "tp": "tape", "zp": "ZIP disk", "pr": "printer",
                 "ne": "network device", "am": "network device", "sn": "network device"}
ADAPTER_SKIPS = re.compile(r"(?i)\.(tar|tgz|gz|bz2|tbz2|xz|zst|z|zip|zipx|rar|lzh|lha|lzo|lz4|arj|dmg|hqx|"
                           r"cpt|7z|s7z|cue|rom_loaded)$")


def adapter_claim(name):
    """what a ZuluSCSI or BlueSCSI makes of a file in its card's top folder,
    going by the name alone: (kind, SCSI ID), the ID None if it gives the file
    the first free one; None if it leaves the file alone. Older firmware does
    not skip .txt files: README.txt is a removable disk (RE)"""
    kind = ADAPTER_KINDS.get(name[:2].lower())
    if not kind or ADAPTER_SKIPS.search(name):
        return None
    return kind, int(name[2]) if name[2:3] in tuple("01234567") else None


def warn_names(names, log):
    """an image file's name, for whoever copies it to an adapter's card as it is"""
    seen = {}
    for n in names:
        c = adapter_claim(n)
        if c and c[0] != "hard disk":
            log("NOTE: on a ZuluSCSI's or BlueSCSI's card the name %s means a %s, not a hard disk: "
                "call it HD%d.bin there" % (n, c[0], names.index(n)))
        elif c and c[1] is not None:
            if c[1] in seen:
                log("NOTE: on a ZuluSCSI's or BlueSCSI's card %s and %s both claim SCSI ID %d: "
                    "give one another number there (HD1...)" % (seen[c[1]], n, c[1]))
            seen.setdefault(c[1], n)


def finish_card(a, built, order, log, outputs=()):
    """put the built image and the adapter's files on the card"""
    d = a.out
    ours = {"HD0.bin": 0}
    if "net" in order:
        ours["NE4.img"] = 4
    for o in outputs:
        ours[o["card"]] = adapter_claim(o["card"])[1]
    for n in sorted(os.listdir(d)):
        c = adapter_claim(n)
        if n in ours or not c or not os.path.isfile(os.path.join(d, n)):
            continue
        kind, scsi_id = c
        if scsi_id is None or scsi_id in ours.values() or (kind == "network device" and scsi_id != 4):
            log("card: WARNING: the adapter takes %s for a %s at %s, because of how its name starts; "
                "it can hide a disk or the network. Remove or rename it." % (
                    n, kind, "the first free SCSI ID" if scsi_id is None else "SCSI ID %d" % scsi_id))
    log("card: copying the image to", os.path.join(d, "HD0.bin"), "(a minute or more on an SD card)")
    shutil.copyfile(built, os.path.join(d, "HD0.bin"))
    if "net" in order:
        open(os.path.join(d, "NE4.img"), "wb").close()
        log("card: NE4.img (the network device at SCSI ID 4)")
    write_card_ini(os.path.join(d, CARD_INI[a.card]), a.card, a.wifi_ssid,
                   a.wifi_password or os.environ.get("ASV_WIFI_PASSWORD", ""), log)


def main():
    # the window's Stop (and a plain kill): leave through the finally that
    # stops Hatari, or it runs on, hidden, still writing the image
    signal.signal(signal.SIGTERM, lambda *a: sys.exit("stopped"))
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--list", action="store_true", help="list the features and exit")
    ap.add_argument("--base", help="the base image (left untouched)")
    ap.add_argument("--out", help="the image to build")
    ap.add_argument("--features", default="", help="comma-separated feature names")
    ap.add_argument("--set", action="append", default=[], metavar="FEATURE.OPTION=VALUE")
    ap.add_argument("--work", help="scratch directory (default: next to --out)")
    ap.add_argument("--hatari", default=default_hatari(),
                    help="Hatari (the fork with --scsi-net) for the in-ASV steps")
    ap.add_argument("--tos", default="/usr/share/hatari/tos306us.img", help="TOS 3.06 ROM image")
    ap.add_argument("--display", default="auto", help="xvfb | dummy | window | :N (where Hatari shows)")
    ap.add_argument("--card", choices=sorted(CARD_INI), help="--out is an SD card (folder) for this adapter")
    ap.add_argument("--wifi-ssid", default="", help="with --card: the WiFi network's name")
    ap.add_argument("--wifi-password", default="", help="with --card: its password (or $ASV_WIFI_PASSWORD)")
    ap.add_argument("--deadline", type=int, default=3600, help="seconds for the in-ASV steps")
    a = ap.parse_args()
    features = load_features()
    if a.list:
        for n, f in features.items():
            req = " (needs %s)" % ", ".join(f["requires"]) if f.get("requires") else ""
            sec = f.get("secret", [])
            opts = "".join("\n      %s=%s" % (k, "(secret: or $%s)" % secret_env(n, k) if k in sec else v)
                           for k, v in f.get("options", {}).items())
            print("  %-16s %s (version %s)%s\n      %s%s" % (n, f["title"], f.get("version", 1), req, f["description"], opts))
        return
    if not (a.base and a.out):
        ap.error("--base and --out are needed (or --list)")
    picked = [n for n in a.features.split(",") if n]
    order = resolve(features, picked)
    # said now, not by Hatari halfway through (on Windows it stops in a
    # message box nobody sees and the build never ends)
    if any(features[n].get("guest") for n in order) and not os.path.isfile(a.tos):
        raise SystemExit("no TOS ROM at %s: give your TOS 3.06 image with --tos FILE" % a.tos)
    opts = {}
    for s in a.set:
        k, v = s.split("=", 1)
        feat, opt = k.split(".", 1)
        opts.setdefault(feat, {})[opt] = v
    # a feature's secret options (passwords) also come from the environment,
    # ASV_SECRET_<FEATURE>_<OPTION>, so they need not be on the command line
    for n in order:
        for k in features[n].get("secret", []):
            ev = secret_env(n, k)
            if os.environ.get(ev) and k not in opts.get(n, {}):
                opts.setdefault(n, {})[k] = os.environ[ev]
    card_out = final = None
    if a.card:
        if not os.path.isdir(a.out):
            sys.exit("--card: %s is not a folder (give the SD card or a folder)" % a.out)
        card_out = a.out
        work = a.work or tempfile.mkdtemp(prefix="asv-patcher-")
        a.out = os.path.join(work, "HD0.bin")      # built here, copied to the card at the end
    else:
        work = a.work or a.out + ".work"
        if os.path.exists(a.out) and os.path.samefile(a.base, a.out):
            sys.exit("--out must not be the base image")
        # built under another name, given its own at the very end: a build that
        # stops half way leaves a bootable image without the original
        # S75rpc (guestrun.py), which must not pass for a finished one
        final = a.out
        a.out += ".unfinished"
    os.makedirs(work, exist_ok=True)
    logf = open(os.path.join(work, "build.log"), "a")
    def log(*m):
        line = time.strftime("%H:%M:%S ") + " ".join(str(x) for x in m)
        print(line); logf.write(line + "\n"); logf.flush()
    log("base", a.base, "->", card_out or final)
    if card_out:
        log("build folder (logs; removed when the build succeeds):", work)
    release = "source"          # which patcher: recorded in the image's /etc/asvfeatures
    if bundle_dir():
        m = json.load(open(os.path.join(bundle_dir(), "MANIFEST.json")))
        log("bundle:", m.get("name", "?"), "sp1", m.get("sp1", "?"))
        release = re.sub(r"[^A-Za-z0-9._-]", "_", m.get("name", "bundle"))
    if os.path.exists(a.out) and os.path.samefile(a.base, a.out):
        sys.exit("--out must not be the base image")
    if open(a.base, "rb").read(4) == b"LZIP":
        log("unpacking the lzip base")
        log(lunzip(a.base, a.out))
    else:
        shutil.copyfile(a.base, a.out)
    t = untar(a.out)
    if t:
        log(t)
    img = asvlib.Image(a.out)
    log("image:", img.describe())
    why = other_kernel(img)
    if why:
        os.remove(a.out)
        sys.exit("This base image does not have the 1.1-06 kernel the patcher is made for\n"
                 "(%s).\n"
                 "sp1's ready-made card image (HD0.bin) is one such: it is a finished system,\n"
                 "not a base. Start from a stock image instead, for example asv-ultimate.img.lz\n"
                 "from http://osarchive.ftp.sh/os/asv/diskimages/" % why)
    log("features:", ", ".join(order) or "(none)")
    extras = []                 # what host steps returned: more disks, more output files
    used = {}                   # every feature's options as used: recorded on the system
    def host_step(n):
        f = features[n]
        o = dict(f.get("options", {}))
        o.update(opts.get(n, {}))
        used[n] = o
        if f.get("host"):
            log("== %s: host step" % n)
            spec_path = os.path.join(f["dir"], f["host"])
            import importlib.util
            spec = importlib.util.spec_from_file_location("feat_" + n.replace("-", "_"), spec_path)
            mod = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(mod)
            fw = os.path.join(work, n)
            os.makedirs(fw, exist_ok=True)
            r = mod.run(img, fw, log, **o)
            if isinstance(r, dict):
                extras.append(r)
    for n in order:
        if not features[n].get("host_after_guest"):
            host_step(n)
    if any(features[n].get("guest") for n in order):
        import guestrun
        log("== in-ASV steps: %s" % ", ".join(n for n in order if features[n].get("guest")))
        more = {}
        for r in extras:
            more.update(r.get("guest_disks", {}))
        guestrun.run_guest(img, features, order, work, log, a.hatari, a.tos,
                           display=a.display, extra_disks=more, release=release, used=used,
                           deadline=a.deadline + sum(r.get("guest_seconds", 0) for r in extras))
    for n in order:             # host steps that must not be in the way of the in-ASV boots
        if features[n].get("host_after_guest"):
            host_step(n)
    outputs = [o for r in extras for o in r.get("outputs", [])]
    if card_out:
        built, a.out = a.out, card_out
        finish_card(a, built, order, log, outputs)
        for o in outputs:
            dst = os.path.join(card_out, o["card"])
            log("card: copying %s to %s (%d MB: this can take a long time on an SD card)" % (
                o["what"], dst, os.path.getsize(o["path"]) >> 20))
            try:
                shutil.copyfile(o["path"], dst)
            except OSError as e:
                sys.exit("card: %s could not be written (%s). A file of 4 GB or more needs the "
                         "card formatted as exFAT." % (dst, e))
        logf.close()
        if not a.work:
            shutil.rmtree(work, ignore_errors=True)
        print(time.strftime("%H:%M:%S ") + "done: the SD card files are in " + card_out)
        return
    written = [final]
    for o in outputs:
        stem, ext = os.path.splitext(final)
        dst = stem + o["suffix"] + (ext or ".img")
        if os.path.exists(dst):
            os.remove(dst)
        shutil.move(o["path"], dst)
        written.append(dst)
        log("%s: %s" % (o["what"], dst))
    gc.collect()                # Windows cannot rename a file still mapped
    os.replace(a.out, final)
    warn_names([os.path.basename(p) for p in written], log)
    log("done:", final)


if __name__ == "__main__":
    main()
