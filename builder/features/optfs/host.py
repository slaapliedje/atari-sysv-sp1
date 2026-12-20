"""optfs: grow the system disk image and add a slice for /opt

The stock label (all the 1 GB images): the Atari root sector has one UNX
partition from sector 1 to the end; that partition's sector 0 (disk sector
1) is boot code, pdinfo is disk sector 2 and the VTOC disk sector 3.
Slices 0-3, 5, 6 and f are taken; 7 is free and its device nodes exist.
The disk is made longer, the three sectors are told so, and slice 7 gets
the new room.  ASV refuses a slice that reaches past what pdinfo says the
disk holds, and a slice is at most 2047 MB (byte offsets are 31 bits).
Checked in Hatari on the ultimate image: boots, mkfs, mount, fsck clean.
"""
import os, struct

CYL = 128 * 32                  # sectors in a "cylinder" of the label's geometry (2 MB)
SLICE_MAX = 2047 * 2048         # sectors
SLICE = 7
SIZES = ("1", "2")


def run(img, work, log, size="2"):
    size = str(size)
    if size not in SIZES:
        raise SystemExit("optfs: size must be one of " + ", ".join(SIZES))
    want = min(int(size) * 1024 * 2048, SLICE_MAX)
    with open(img.path, "r+b") as f:
        root = bytearray(f.read(512))
        f.seek(2 * 512)
        pd = bytearray(f.read(512)); vt = bytearray(f.read(512))
        if struct.unpack_from(">L", pd, 4)[0] != 0xCA5E600D or struct.unpack_from(">L", vt, 12)[0] != 0x600DDEEE \
                or root[0x1c7:0x1ca] != b"UNX":
            raise SystemExit("optfs: this image does not have the stock ASV disk label; it is left as it is")
        tag, flag, start, n = struct.unpack_from(">2H2L", vt, 72 + SLICE * 12)
        if n:                   # a base that was grown before
            log("optfs: slice %d is there already (%d MB); the disk is left as it is" % (SLICE, n // 2048))
        else:
            old = struct.unpack_from(">L", root, 0x1c2)[0]
            f.seek(0, 2)
            if f.tell() != old * 512 or struct.unpack_from(">2L", root, 0x1ca) != (1, old - 1):
                raise SystemExit("optfs: the image's size and its label do not agree; it is left as it is")
            booted = sum(struct.unpack(">256H", root)) & 0xffff == 0x1234
            start = -(-old // CYL) * CYL
            n = want
            total = -(-(start + n) // CYL) * CYL
            struct.pack_into(">L", root, 0x1c2, total)
            struct.pack_into(">2L", root, 0x1ca, 1, total - 1)
            if booted:          # the root sector stays a boot sector
                struct.pack_into(">H", root, 0x1fe, 0)
                struct.pack_into(">H", root, 0x1fe, (0x1234 - sum(struct.unpack(">256H", root))) & 0xffff)
            struct.pack_into(">L", pd, 24, total // CYL)
            struct.pack_into(">L", pd, 88, total)
            struct.pack_into(">L", pd, 136, total)
            struct.pack_into(">2H2L", vt, 72 + SLICE * 12, 8, 0, start, n)
            struct.pack_into(">2H2L", vt, 72 + 15 * 12, *struct.unpack_from(">2H", vt, 72 + 15 * 12), 0, total)
            f.truncate(total * 512)
            f.seek(0); f.write(root)
            f.seek(2 * 512); f.write(pd); f.write(vt)
            log("optfs: disk %d MB -> %d MB, slice %d for /opt: %d MB at sector %d" % (
                old // 2048, total // 2048, SLICE, n // 2048, start))
    pay = os.path.join(work, "payload"); os.makedirs(pay, exist_ok=True)
    with open(os.path.join(pay, "options"), "w", newline="\n") as f:
        f.write("slice=%d\nsectors=%d\n" % (SLICE, n))
    return {"guest_seconds": 600}
