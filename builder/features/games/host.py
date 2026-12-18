"""games: asv-games' packages (its mkpkg.sh writes them to dist/), for pkgadd"""
import os, shutil

# option -> the packages it brings: (file name's start, the package's name)
SETS = {"nethack": [("nethack-", "NETHACK")],
        "city": [("ttycity-", "TTYCITY"), ("vtcity-", "VTCITY")],
        "bsdgames": [("bsdgames-", "BSDGAMES")]}


def newest(dist, start):
    """the newest dist/START*.pkg"""
    # no glob: the frozen patcher program does not carry that module
    c = [os.path.join(dist, f) for f in (os.listdir(dist) if os.path.isdir(dist) else [])
         if f.startswith(start) and f.endswith(".pkg")]
    c.sort(key=os.path.getmtime)
    if not c:
        raise SystemExit("games: no %s*.pkg in %s (asv-games: sh mkpkg.sh)" % (start, dist))
    return c[-1]


def run(img, work, log, nethack="yes", city="yes", bsdgames="yes", dist="~/dev/asv-games/dist"):
    dist = os.path.expanduser(dist)
    want = {"nethack": nethack, "city": city, "bsdgames": bsdgames}
    pay = os.path.join(work, "payload")
    shutil.rmtree(pay, ignore_errors=True); os.makedirs(pay)
    lines = []
    for opt in ("nethack", "city", "bsdgames"):
        if want[opt] not in ("yes", "no"):
            raise SystemExit("games: %s is yes or no" % opt)
        if want[opt] != "yes":
            continue
        for start, name in SETS[opt]:
            src = newest(dist, start)
            # a short name: the build's disk is a V7 tar
            shutil.copy(src, os.path.join(pay, name.lower() + ".pkg"))
            lines.append("%s %s.pkg" % (name, name.lower()))
            log("games: %s (%d KB)" % (os.path.basename(src), os.path.getsize(src) >> 10))
    if not lines:
        raise SystemExit("games: nothing chosen (nethack, city and bsdgames are all no)")
    open(os.path.join(pay, "list"), "w", newline="\n").write("\n".join(lines) + "\n")
    return {"guest_seconds": 240 * len(lines)}
