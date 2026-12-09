#!/usr/bin/env python3
"""asvbuild.py - build an Atari System V disk image from a base image and
the features you pick (the sp1 patcher).

    asvbuild.py --list
    asvbuild.py --base BASE.img --out NEW.img --features kernel-ttram[,...]
                [--set kernel-ttram.ttram_mb=128] [--work DIR]

A feature is a directory under features/ with feature.json (title,
description, requires, options), an optional host.py (run(img, work,
log, **options): patches the image from the host through asvlib) and
an install script that runs inside ASV under Hatari.

With a release bundle (bundle/ beside this script, made by mkbundle.py)
nothing is compiled: a feature.json's "bundle" map points options at the
bundle's prebuilt files, and Hatari comes from bundle/hatari/.
"""
import argparse, json, os, shutil, subprocess, sys, time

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
    return os.path.expanduser("~/dev/hatari-tt/build/src/hatari")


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

def main():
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
    ap.add_argument("--deadline", type=int, default=3600, help="seconds for the in-ASV steps")
    a = ap.parse_args()
    features = load_features()
    if a.list:
        for n, f in features.items():
            req = " (needs %s)" % ", ".join(f["requires"]) if f.get("requires") else ""
            opts = "".join("\n      %s=%s" % kv for kv in f.get("options", {}).items())
            print("  %-16s %s%s\n      %s%s" % (n, f["title"], req, f["description"], opts))
        return
    if not (a.base and a.out):
        ap.error("--base and --out are needed (or --list)")
    picked = [n for n in a.features.split(",") if n]
    order = resolve(features, picked)
    opts = {}
    for s in a.set:
        k, v = s.split("=", 1)
        feat, opt = k.split(".", 1)
        opts.setdefault(feat, {})[opt] = v
    work = a.work or a.out + ".work"
    os.makedirs(work, exist_ok=True)
    logf = open(os.path.join(work, "build.log"), "a")
    def log(*m):
        line = time.strftime("%H:%M:%S ") + " ".join(str(x) for x in m)
        print(line); logf.write(line + "\n"); logf.flush()
    log("base", a.base, "->", a.out)
    if bundle_dir():
        m = json.load(open(os.path.join(bundle_dir(), "MANIFEST.json")))
        log("bundle:", m.get("name", "?"), "sp1", m.get("sp1", "?"))
    if os.path.exists(a.out) and os.path.samefile(a.base, a.out):
        sys.exit("--out must not be the base image")
    if open(a.base, "rb").read(4) == b"LZIP":
        log("unpacking the lzip base")
        log(lunzip(a.base, a.out))
    else:
        shutil.copyfile(a.base, a.out)
    img = asvlib.Image(a.out)
    log("image:", img.describe())
    log("features:", ", ".join(order) or "(none)")
    for n in order:
        f = features[n]
        o = dict(f.get("options", {}))
        o.update(opts.get(n, {}))
        if f.get("host"):
            log("== %s: host step" % n)
            spec_path = os.path.join(f["dir"], f["host"])
            import importlib.util
            spec = importlib.util.spec_from_file_location("feat_" + n.replace("-", "_"), spec_path)
            mod = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(mod)
            fw = os.path.join(work, n)
            os.makedirs(fw, exist_ok=True)
            mod.run(img, fw, log, **o)
    if any(features[n].get("guest") for n in order):
        import guestrun
        log("== in-ASV steps: %s" % ", ".join(n for n in order if features[n].get("guest")))
        guestrun.run_guest(img, features, order, work, log, a.hatari, a.tos,
                           display=a.display, deadline=a.deadline)
    log("done:", a.out)


if __name__ == "__main__":
    main()
