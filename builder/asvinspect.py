#!/usr/bin/env python3
"""asvinspect - what an Atari System V image or SD card has, read from the
host without booting it: its file systems, the features the patcher
installed (/etc/opt/sp1/features) against what this patcher offers, and a
few facts about the system (name, root's home, mounts, boot code).

    asvinspect.py IMAGE            # an image file (HD0.bin, *.img, *.hda)
    asvinspect.py FOLDER           # an SD card or folder holding HD0.bin
    asvinspect.py --json IMAGE     # the same as JSON (the window uses it)

Read-only: the image is opened for reading and nothing is written.
"""
import argparse, json, os, re, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import asvlib                           # noqa: E402
from ufs import UFS                     # noqa: E402  (asvlib put sp1/tools on the path)



def find_image(path):
    """an image file, or the system disk in a card folder"""
    if os.path.isdir(path):
        for n in sorted(os.listdir(path)):
            if n.upper() == "HD0.BIN" or re.match(r"(?i)^hd0.*\.(bin|img|hda)$", n):
                return os.path.join(path, n)
        raise SystemExit("%s: no HD0.bin (the system disk) in this folder" % path)
    if path.lower().endswith(".lz"):
        raise SystemExit("%s: packed with lzip; the patcher unpacks it when it builds, "
                         "but to inspect it unpack it first (lunzip)" % path)
    if not os.path.isfile(path):
        raise SystemExit("%s: no such file" % path)
    return path


def read(u, name):
    try:
        return u.read(u.lookup(name)).decode("latin1")
    except (KeyError, IndexError, AssertionError):
        return None


def record(text):
    """[(name, version, patcher, date)] from a features record"""
    out = []
    for l in (text or "").splitlines():
        if not l.strip() or l.startswith("#"):
            continue
        f = l.split()
        if re.match(r"^[a-z0-9-]+$", f[0]):
            try:
                v = int(f[1]) if len(f) > 1 else 0
            except ValueError:
                v = 0
            out.append((f[0], v, f[2] if len(f) > 2 else "", f[3] if len(f) > 3 else ""))
    return out


def changes_since(f, have):
    """[(version, text)] of a feature's changes newer than version have"""
    ch = f.get("changes", {})
    return sorted((int(k), t) for k, t in ch.items() if int(k) > have)


def boot_code(path):
    """what starts the system: the stock loader, or ours that also boots
    from ACSI and IDE (the diskboot feature); found the way
    bootdev/patch-loader.py finds it"""
    f = open(path, "rb")
    rd = lambda sec, n=1: (f.seek(sec * 512), f.read(512 * n))[1]
    root = rd(0)
    part = None
    for i in range(4):
        e = root[0x1c6 + 12 * i:0x1c6 + 12 * i + 12]
        if e[0] & 0xf9 == 0x41:
            part = struct.unpack(">I", e[4:8])[0]
            break
    if part is None:
        return "no System V partition in the root sector"
    vtoc = rd(part + 2)
    slices = [struct.unpack(">HHII", vtoc[72 + 12 * i:84 + 12 * i]) for i in range(16)]
    pick = struct.unpack(">I", vtoc[32:36])[0]
    boot = slices[pick] if pick < 16 and pick else next((s for s in slices if s[0] == 1), None)
    if not boot:
        return "no boot slice"
    hdr = rd(boot[2])
    magic, count, addr = struct.unpack(">III", hdr[0:12])
    if magic != 0xABCDEFFF:
        return "no loader in the boot slice"
    name = hdr[12:0x70].split(b"\0")[0].decode("latin1").strip()
    entry = rd(boot[2] + 1)[0x20:0x28]
    if entry[:2] == bytes.fromhex("4eb9"):
        how = "boots from SCSI, ACSI and IDE (diskboot)"
    elif entry[:4] == bytes.fromhex("518423c4"):
        how = "stock loader, SCSI only"
    else:
        how = "a loader this patcher does not know"
    return "%s (%s)" % (how, name) if name else how


def inspect(path):
    img = asvlib.Image(path)
    u = UFS(path, img.root.base)
    info = {"image": path, "size_mb": os.path.getsize(path) >> 20,
            "filesystems": [{"kind": k, "offset": b, "size_mb": s >> 20} for k, b, s in img.parts]}
    rec = read(u, "/etc/opt/sp1/features")
    where = "/etc/opt/sp1/features"
    if rec is None:
        rec = read(u, "/etc/asvfeatures")
        where = "/etc/asvfeatures" if rec is not None else None
    info["record"] = where
    info["installed"] = [{"name": n, "version": v, "patcher": p, "date": d} for n, v, p, d in record(rec)]
    node = read(u, "/etc/nodename")
    info["hostname"] = node.strip() if node else None
    pw = read(u, "/etc/passwd") or ""
    users = []
    for l in pw.splitlines():
        f = l.split(":")
        if len(f) >= 7:
            uid = int(f[2]) if f[2].isdigit() else -1
            if f[0] == "root":
                info["root_home"] = f[5]
            elif uid >= 100 and uid < 60000:
                users.append(f[0])
    info["users"] = users
    vfs = read(u, "/etc/vfstab") or ""
    info["mounts"] = [l.split()[2] + " " + l.split()[3] for l in vfs.splitlines()
                      if l.strip() and not l.startswith("#") and len(l.split()) >= 4
                      and l.split()[2].startswith("/")]
    it = read(u, "/etc/inittab") or ""
    m = re.search(r"^[^:]*:(\d):initdefault:", it, re.M)
    info["runlevel"] = int(m.group(1)) if m else None
    info["boot"] = boot_code(path)
    return info


def compare(info, features):
    have = {r["name"]: r["version"] for r in info["installed"]}
    rows = []
    for n, f in sorted(features.items()):
        v = f.get("version", 1)
        h = have.get(n)
        rows.append({"name": n, "title": f["title"], "available": v, "installed": h,
                     "live": f.get("live", True) is not False,
                     "changes": [{"version": k, "text": t} for k, t in changes_since(f, h)] if h is not None else []})
    for n in sorted(set(have) - set(features)):
        rows.append({"name": n, "title": "(not in this patcher)", "available": None,
                     "installed": have[n], "live": False, "changes": []})
    return rows


def main():
    ap = argparse.ArgumentParser(description="Show what an ASV image or SD card has, without booting it.")
    ap.add_argument("path", help="an image file, or a folder (SD card) with HD0.bin")
    ap.add_argument("--json", action="store_true", help="print JSON")
    a = ap.parse_args()
    path = find_image(a.path)
    try:
        info = inspect(path)
    except RuntimeError as e:
        raise SystemExit("%s: does not look like an Atari System V disk (%s)" % (path, e))
    import asvbuild
    info["features"] = compare(info, asvbuild.load_features())
    if a.json:
        print(json.dumps(info, indent=1))
        return
    print("%s (%d MB)" % (path, info["size_mb"]))
    print("  file systems: " + ", ".join("%s %d MB" % (f["kind"], f["size_mb"]) for f in info["filesystems"]))
    for k, label in (("hostname", "name"), ("root_home", "root's home"), ("runlevel", "starts in run level")):
        if info.get(k) is not None:
            print("  %s: %s" % (label, info[k]))
    if info["users"]:
        print("  users: " + ", ".join(info["users"]))
    if info["mounts"]:
        print("  mounts: " + ", ".join(info["mounts"]))
    print("  boot code: " + info["boot"])
    if not info["record"]:
        print("\n  No feature record: a stock image, or one built before the patcher kept one")
        print("  (patcher 1.2). Live update would offer every feature as new.")
    print("\n  %-13s %-14s %s" % ("feature", "on the image", "this patcher"))
    for r in info["features"]:
        if r["installed"] is None:
            continue
        av = "-" if r["available"] is None else "version %d" % r["available"]
        mark = "  NEWER" if r["available"] and r["installed"] < r["available"] else ""
        when = next(("  (%s, %s)" % (x["patcher"], x["date"]) for x in info["installed"]
                     if x["name"] == r["name"] and x["patcher"]), "")
        print("  %-13s version %-6d %s%s%s" % (r["name"], r["installed"], av, mark, when))
        for c in r["changes"]:
            print("      %d: %s" % (c["version"], c["text"]))
    rest = [r["name"] for r in info["features"] if r["installed"] is None]
    if rest:
        print("\n  not installed: " + ", ".join(rest))


if __name__ == "__main__":
    main()
