"""asvlib - an Atari System V disk image from the host: the partitions,
the root UFS (sp1/tools/ufs.py) and /stand's BFS (sp1/release/bfs.py).

    img = Image("asv.img")          # finds root, /var, /home (UFS) and /stand (BFS)
    data = img.root.read("/boot/KERNEL")
    img.root.write("/boot/KERNEL", data)      # same size, in place
    img.stand.write("unix", data)             # within the blocks it has
"""
import mmap, os, struct, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
SP1 = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(SP1, "tools"))
from ufs import UFS                     # noqa: E402


def windows_certificates():
    """On Windows, trust the CA list packed in the program (certifi) besides
    Windows' own store. A Windows that is new or seldom updated lacks many
    roots: it fetches one when a program of its own meets it, which Python
    cannot make it do, and the AMIX download then failed with
    CERTIFICATE_VERIFY_FAILED. Python loads both, so a company's own root in
    the store still counts. frozen.py does the like on Linux and the Mac."""
    if sys.platform == "win32" and not os.environ.get("SSL_CERT_FILE"):
        try:
            import certifi
            os.environ["SSL_CERT_FILE"] = certifi.where()
        except ImportError:
            pass


windows_certificates()

BFS_PY = os.path.join(SP1, "release", "bfs.py")


def scan(path):
    """(kind, byte offset, size) of every UFS and BFS file system on the
    image, in disk order: the file systems are found by their magic, not
    the partition table, so an image with any layout works"""
    f = open(path, "rb")
    m = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
    out = []
    p = 0
    while True:
        p = m.find(b"\x00\x01\x19\x54", p)
        if p < 0:
            break
        base = p - 0x55c - 8192
        if base >= 0 and base % 512 == 0:
            sb = m[base + 8192:base + 8192 + 1400]
            g = lambda o: struct.unpack(">i", sb[o:o + 4])[0]
            if g(48) in (4096, 8192) and g(52) in (512, 1024, 2048):
                size = g(36) * g(52)
                out.append(("ufs", base, size))
                p = base + size            # past this file system's copies
                continue
        p += 4
    p = 0
    while True:
        p = m.find(b"\x1b\xad\xfa\xce", p)
        if p < 0:
            break
        if p % 512 == 0:
            start, end = struct.unpack(">II", m[p + 4:p + 12])
            # a real superblock: the inode records fill 512..start exactly
            # (62 bytes each) and the data end lies inside the image; the
            # magic also occurs inside files (the loader's own copies)
            if 512 < start < end and (start - 512) % 62 == 0 and p + end < len(m):
                out.append(("bfs", p, end + 1))
        p += 4
    m.close()
    return sorted(out, key=lambda t: t[1])


def child_env(**more):
    """the environment for a program that is not the patcher: without the
    frozen patcher's own library folder, which PyInstaller puts first in
    LD_LIBRARY_PATH (Hatari got the patcher's X libraries with it, and hung
    at System V's boot loader), and without its Qt and Python settings"""
    env = dict(os.environ)
    if getattr(sys, "frozen", False):
        for k in ("LD_LIBRARY_PATH", "DYLD_LIBRARY_PATH", "LIBPATH"):
            env.pop(k, None)
            if k + "_ORIG" in env:
                env[k] = env.pop(k + "_ORIG")
        for k in list(env):
            if k.startswith(("_PYI_", "_MEI", "PYSIDE6_")) or k in ("QT_PLUGIN_PATH", "QML2_IMPORT_PATH"):
                del env[k]
    env.update(more)
    return env


class Root:
    """the root UFS: whole-file reads and same-size in-place writes"""
    def __init__(self, path, base):
        self.path, self.base = path, base

    def read(self, name):
        u = UFS(self.path, self.base)
        return u.read(u.lookup(name))

    def write(self, name, data):
        u = UFS(self.path, self.base, rw=True)
        u.overwrite(u.lookup(name), data)

    def ls(self, name):
        u = UFS(self.path, self.base)
        return sorted(n for n in u.dir(u.lookup(name)) if n not in (".", ".."))


class Stand:
    """/stand (BFS) through bfs.py: get, put (same blocks), add (at the end)"""
    def __init__(self, path, base):
        self.path, self.base = path, base

    def _run(self, *args):
        r = subprocess.run([sys.executable, "-I", BFS_PY, self.path, hex(self.base)] + list(args),
                           capture_output=True, text=True)
        if r.returncode:
            raise RuntimeError("bfs.py %s: %s" % (" ".join(args), r.stderr.strip()))
        return r.stdout

    def ls(self):
        return [l.split()[-1] for l in self._run("ls").splitlines()
                if l.startswith(" ") and not l.strip().startswith("last")]

    def read(self, name):
        tmp = self.path + ".bfs.tmp"
        self._run("get", name, tmp)
        d = open(tmp, "rb").read()
        os.unlink(tmp)
        return d

    def write(self, name, data):
        tmp = self.path + ".bfs.tmp"
        open(tmp, "wb").write(data)
        try:
            self._run("put", name, tmp)
        finally:
            os.unlink(tmp)


class Image:
    def __init__(self, path):
        self.path = path
        self.parts = scan(path)
        ufs = [p for p in self.parts if p[0] == "ufs"]
        bfs = [p for p in self.parts if p[0] == "bfs"]
        if not ufs or not bfs:
            raise RuntimeError("%s: no root UFS and /stand BFS found (%s)" % (path, self.parts))
        self.root = Root(path, ufs[0][1])
        self.stand = Stand(path, bfs[0][1])
        self.var = Root(path, ufs[1][1]) if len(ufs) > 1 else None
        self.home = Root(path, ufs[2][1]) if len(ufs) > 2 else None

    def describe(self):
        return ", ".join("%s@0x%X %d MB" % (k, b, s >> 20) for k, b, s in self.parts)
