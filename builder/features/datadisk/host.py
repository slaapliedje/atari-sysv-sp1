"""datadisk: a labelled, empty second disk image; install.sh formats it

The label is ASV's own (an Atari root sector with one UNX partition,
then pdinfo and the VTOC in the two sectors after the partition's first,
as on the system disk), written here so that ASV's partinit, which fails
on disks over about 2 GB, is not needed.  Slices are at most 2047 MB:
the most ASV's mkfs and raw disk devices reach (byte offsets are 31
bits).  Measured in Hatari: a 2047 MB slice formats, mounts and checks,
also when it starts past the 6 GB mark; a 4 GB slice does not.
"""
import os, struct

CYL = 128 * 32                  # sectors in a "cylinder" of the label's geometry (2 MB)
SLICE_MAX = 2047 * 2048         # sectors
SLICE_MIN = 64 * 2048
SIZES = ("1", "2", "4", "8", "16")
IDS = ("1", "2", "3", "5", "6")


def layout(gb):
    """[(start, sectors)] for the slices of a disk of GB gigabytes"""
    total = gb * 1024 * 2048
    parts, pos = [], CYL
    while total - pos >= SLICE_MIN:      # a tail smaller than that is left unused
        n = min(SLICE_MAX, total - pos)
        parts.append((pos, n)); pos += n
    return parts, pos


def label(parts, total):
    root = bytearray(512)
    struct.pack_into(">L", root, 0x1c2, total)
    root[0x1c6:0x1ca] = b"\x01UNX"
    struct.pack_into(">2L", root, 0x1ca, 1, total - 1)
    assert sum(struct.unpack(">256H", root)) & 0xffff != 0x1234    # not a boot sector
    pd = bytearray(512)
    struct.pack_into(">3L", pd, 0, 0, 0xCA5E600D, 0)
    struct.pack_into(">4L", pd, 24, total // CYL, 128, 32, 512)
    struct.pack_into(">2L", pd, 84, 4, total)       # the allocatable disk
    struct.pack_into(">L", pd, 136, total)
    vt = bytearray(512)
    struct.pack_into(">2L", vt, 12, 0x600DDEEE, 1)
    struct.pack_into(">2H", vt, 28, 512, 16)
    for i in range(16):
        struct.pack_into(">2H2L", vt, 72 + i * 12, 0, 1, 0, 0)          # unused, unmountable
    for i, (st, n) in enumerate(parts):
        struct.pack_into(">2H2L", vt, 72 + i * 12, 8, 0, st, n)         # V_HOME
    struct.pack_into(">2H2L", vt, 72 + 15 * 12, 7, 1, 0, total)        # the whole disk
    return bytes(root), bytes(pd), bytes(vt)


def run(img, work, log, size="2", id="1"):
    size, id = str(size), str(id)
    if size not in SIZES:
        raise SystemExit("datadisk: size must be one of " + ", ".join(SIZES))
    if id not in IDS:
        raise SystemExit("datadisk: id must be one of " + ", ".join(IDS))
    parts, total = layout(int(size))
    assert len(parts) <= 15
    path = os.path.join(work, "data.img")
    root, pd, vt = label(parts, total)
    with open(path, "wb") as f:
        f.truncate(total * 512)
        f.write(root); f.seek(2 * 512); f.write(pd); f.write(vt)
    pay = os.path.join(work, "payload"); os.makedirs(pay, exist_ok=True)
    with open(os.path.join(pay, "options"), "w", newline="\n") as f:
        f.write("id=%s\n" % id)
    with open(os.path.join(pay, "slices"), "w", newline="\n") as f:
        for i, (st, n) in enumerate(parts):
            f.write("%x %d /data%s\n" % (i, n, "" if i == 0 else str(i + 1)))
    log("datadisk: %s GB at SCSI ID %s, %d filesystem%s (%s)" % (
        size, id, len(parts), "" if len(parts) == 1 else "s",
        ", ".join("%d MB" % (n // 2048) for _, n in parts)))
    # the in-ASV steps get the disk at SCSI ID 1 (2 and 3 are theirs); asvbuild puts the image
    # beside the system's at the end; formatting needs time
    return {"guest_disks": {1: path},
            "outputs": [{"path": path, "suffix": "-data", "card": "HD%s.bin" % id,
                         "what": "the data disk (SCSI ID %s)" % id}],
            "guest_seconds": 400 * len(parts)}
