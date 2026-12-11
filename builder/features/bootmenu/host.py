"""bootmenu: put sp1's root-sector boot menu (tools/rootmenu) in the image's
sector 0, in place of the boot code (bytes 0 to 0x1BF), keeping the
partition table, and make the sector's words add up to 0x1234 again."""
import os, struct

HERE = os.path.dirname(os.path.abspath(__file__))
TSECS = 7               # rootmenu.s: the countdown byte


def install(path, seconds=5, log=print):
    code = bytearray(open(os.path.join(HERE, "rootmenu.bin"), "rb").read())
    if len(code) > 0x1C0:
        raise SystemExit("rootmenu.bin is %d bytes, more than a root sector's 448" % len(code))
    s = int(seconds)
    if not 0 <= s <= 9:
        raise SystemExit("bootmenu: seconds must be 0 to 9, not %s" % seconds)
    code[TSECS] = s
    with open(path, "r+b") as f:
        sec = bytearray(f.read(512))
        if not any(sec[0x1C6 + 12 * i] & 1 and sec[0x1C6 + 12 * i + 1:0x1C6 + 12 * i + 4] == b"UNX"
                   for i in range(4)):
            raise SystemExit("bootmenu: no System V (UNX) partition in the root sector's table")
        sec[0:0x1C0] = code + bytes(0x1C0 - len(code))
        sec[0x1FE:0x200] = b"\0\0"
        total = sum(struct.unpack(">256H", bytes(sec))) & 0xFFFF
        sec[0x1FE:0x200] = struct.pack(">H", (0x1234 - total) & 0xFFFF)
        assert sum(struct.unpack(">256H", bytes(sec))) & 0xFFFF == 0x1234
        f.seek(0); f.write(sec)
    log("root sector: boot menu, %s" % ("%d s countdown" % s if s else "no menu (System V at once)"))


def run(img, work, log, seconds=5):
    install(img.path, seconds, log)
