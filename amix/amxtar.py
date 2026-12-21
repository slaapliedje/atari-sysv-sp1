#!/usr/bin/env python3
"""amxtar.py CORE-PKG|--fetch OUT.tar - amx.tar, AMIX 2.1's shared C library
for /usr/amx on Atari System V, from AMIX's own core package: what
mksysroot.sh's amx step makes, in Python alone (no cpio or tar programs,
so it runs on Windows too).

    amxtar.py core-2.1.pkg amx.tar
    amxtar.py --fetch amx.tar [--cache DIR]      (from pkg.amigaux.org)

--fetch downloads core-2.1.pkg from the AMIX package server (AMIX_PKG_SERVER,
default https://pkg.amigaux.org) and checks it against the catalog's MD5.
The libraries are Commodore's: the tar is made on the user's own computer
and belongs in no repository or download.
"""
import hashlib, io, os, sys, time, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from amixify import amixify                     # noqa: E402

SERVER = os.environ.get("AMIX_PKG_SERVER", "https://pkg.amigaux.org")
LIBS = ("libc.so.1", "ld.so.1", "libsocket.so", "libnsl.so", "libsockhost.so", "libsockdns.so", "libdl.so",
        "straddr.so", "tcpip.so", "resolv.so")
# AMIX's libnsl reads /etc/netconfig and loads the name-to-address modules
# it names; ASV's /etc/netconfig names ASV's own, which an AMIX program
# cannot use (ToolTalk's ttsession then fails to register with rpcbind and
# exits). libnsl gets a netconfig of its own, the same length, which the amx
# feature writes naming AMIX's modules in /usr/amx.
NETCONFIG, AMX_NETCONFIG = b"/etc/netconfig\0", b"/usr/amx/netcf\0"


def cpio_entries(d, pos):
    """(name, mode, mtime, data) for each entry of the cpio archive at pos
    (newc, crc or odc), and the offset after its TRAILER!!!"""
    out = []
    while True:
        magic = d[pos:pos + 6]
        if magic in (b"070701", b"070702"):
            h = d[pos:pos + 110]
            mode, mtime = int(h[14:22], 16), int(h[46:54], 16)
            size, nlen = int(h[54:62], 16), int(h[94:102], 16)
            name = d[pos + 110:pos + 110 + nlen - 1]
            p = (pos + 110 + nlen + 3) & ~3
            data = d[p:p + size]
            pos = (p + size + 3) & ~3
        elif magic == b"070707":
            h = d[pos:pos + 76]
            mode, mtime = int(h[18:24], 8), int(h[48:59], 8)
            nlen, size = int(h[59:65], 8), int(h[65:76], 8)
            name = d[pos + 76:pos + 76 + nlen - 1]
            p = pos + 76 + nlen
            data = d[p:p + size]
            pos = p + size
        else:
            raise ValueError("bad cpio header at %d" % pos)
        if name == b"TRAILER!!!":
            return out, pos
        out.append((name.decode("latin1"), mode, mtime, data))


def datastream_files(d):
    """every file in an SVR4 package datastream (pkgtrans format): a text
    header padded to 512 bytes, then cpio archives one after another"""
    pos = (d.index(b"# end of header") // 512 + 1) * 512
    while pos < len(d):
        if d[pos:pos + 6] not in (b"070701", b"070702", b"070707"):
            nxt = [p for p in (d.find(b"070701", pos), d.find(b"070707", pos)) if p >= 0]
            if not nxt:
                return
            pos = min(nxt); continue
        entries, end = cpio_entries(d, pos)
        yield from entries
        pos = (end + 511) // 512 * 512


def v7_tar(members):
    """a V7 tar (what ASV's tar reads) of (name, mode, mtime, data); data
    None for a directory"""
    out = io.BytesIO()
    for name, mode, mtime, data in members:
        h = bytearray(512)
        n = name.encode() + (b"/" if data is None else b"")
        h[0:len(n)] = n
        for off, width, val in ((100, 8, mode & 0o7777), (108, 8, 0), (116, 8, 0),
                                (124, 12, 0 if data is None else len(data)), (136, 12, mtime)):
            s = b"%0*o\0" % (width - 1, val); h[off:off + width] = s
        h[148:156] = b" " * 8
        h[148:156] = b"%06o\0 " % sum(h)
        out.write(h)
        if data:
            out.write(data + b"\0" * ((512 - len(data) % 512) % 512))
    out.write(b"\0" * 1024)
    d = out.getvalue()
    return d + b"\0" * ((10240 - len(d) % 10240) % 10240)


def make(core, log=print):
    """amx.tar's bytes from core-2.1.pkg's"""
    found = {}
    for name, mode, mtime, data in datastream_files(core):
        base = name.rsplit("/", 1)[-1]
        if base in LIBS and name.endswith("usr/lib/" + base) and data:
            found[base] = (mtime, data)
    if "libc.so.1" not in found or "ld.so.1" not in found:
        raise SystemExit("amxtar: no usr/lib/libc.so.1 and ld.so.1 in the core package")
    now = int(time.time())
    members = [("amx", 0o775, now, None)]
    for base in LIBS:
        if base not in found:
            continue
        mtime, data = found[base]
        if base == "libnsl.so":
            n = data.count(NETCONFIG)
            data = data.replace(NETCONFIG, AMX_NETCONFIG)
            log("amxtar: libnsl.so: %d netconfig path(s)" % n)
        if base in ("libc.so.1", "ld.so.1"):
            data, n, m, u = amixify(data, base)
            log("amxtar: %s: %d libc reference(s), %d library dir(s), %d login path(s)" % (base, n, m, u))
        members.append(("amx/" + base, 0o755, now, data))
    log("amxtar: %s" % ", ".join(b for b in LIBS if b in found))
    return v7_tar(members)


def fetch(cache, log=print):
    """core-2.1.pkg from the package server (kept in cache), MD5 checked"""
    os.makedirs(cache, exist_ok=True)
    cat = urllib.request.urlopen(SERVER + "/catalog", timeout=60).read().decode("latin1")
    line = next((l for l in cat.splitlines() if l.startswith("core|")), None)
    if not line:
        raise SystemExit("amxtar: no core package in %s/catalog" % SERVER)
    f = line.split("|"); path, md5 = f[3], f[4]
    dest = os.path.join(cache, os.path.basename(path))
    if not (os.path.exists(dest) and hashlib.md5(open(dest, "rb").read()).hexdigest() == md5):
        log("amxtar: downloading %s/pkgs/%s" % (SERVER, path))
        d = urllib.request.urlopen(SERVER + "/pkgs/" + path, timeout=600).read()
        if hashlib.md5(d).hexdigest() != md5:
            raise SystemExit("amxtar: %s does not match the catalog's MD5" % path)
        open(dest, "wb").write(d)
    return open(dest, "rb").read()


if __name__ == "__main__":
    a = sys.argv[1:]
    cache = os.path.join(os.path.expanduser("~"), ".cache", "asv-patcher")
    if "--cache" in a:
        i = a.index("--cache"); cache = a[i + 1]; del a[i:i + 2]
    if len(a) != 2:
        sys.exit(__doc__)
    core = fetch(cache) if a[0] == "--fetch" else open(a[0], "rb").read()
    open(a[1], "wb").write(make(core))
    print("amxtar: wrote", a[1])
