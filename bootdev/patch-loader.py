#!/usr/bin/env python3
"""patch-loader.py IMAGE - put ldacsi.bin (see ldacsi.c) into the boot
loader of an Atari System V disk image, so the image also boots from ACSI.

The boot slice is found as U0boot finds it: the root sector's System V
partition (flag 0x41), its VTOC two sectors in, the slice tagged boot
(1); its first sector (absolute, as the VTOC gives it) is the loader's header (0xABCDEFFF, sector count,
load address, entry at +0x70). The loader is lengthened to take the code
after its BSS, the count raised, and the entry's two instructions
(subq.l #8,d4; move.l d4,bootcontroller) become jsr ldentry; nop. The
loader's heap, which began where its BSS ends, now begins past the code.
U0boot, the partition's first sector, masks every interrupt before its
XBIOS DMAread calls: TOS's ACSI code waits on the 200 Hz timer, so
from ACSI the first of them never returns. Its move.w #0x2700,sr becomes
two nops (its words still add up to 0x1234, by its last word); ldentry
masks them instead, so the loader starts as it always did.
Booting from SCSI is unchanged. Run again on a patched image: the code is brought up to date.
"""
import os, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
LOAD, ORG = 0x1C0000, 0x1D7AB0
ENTRY_AT = 0x1C0020
ENTRY_OLD = bytes.fromhex("518423c4001c7df3")
HEAP_AT, HEAP_OLD = 0x1C87FC, 0x1D7AA0          # the loader's heap pointer: its BSS end


def entry_new(at):
    return bytes.fromhex("4eb9") + struct.pack(">I", at) + bytes.fromhex("4e71")


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    path = sys.argv[1]
    code = open(os.path.join(HERE, "ldacsi.bin"), "rb").read()
    syms = dict((l.split()[2], int(l.split()[0], 16)) for l in open(os.path.join(HERE, "ldacsi.map")) if len(l.split()) == 3)
    if syms.get("_end", 0) - ORG > 0x1000:
        sys.exit("ldacsi.map: the code and its variables pass 4 KB")
    if syms.get("ldentry") != ORG:
        sys.exit("ldacsi.map: ldentry is not at 0x%X" % ORG)
    f = open(path, "r+b")
    rd = lambda sec, n=1: (f.seek(sec * 512), f.read(512 * n))[1]
    root = rd(0)
    part = None
    for i in range(4):
        e = root[0x1c6 + 12 * i:0x1c6 + 12 * i + 12]
        if e[0] & 0xf9 == 0x41:
            part = struct.unpack(">I", e[4:8])[0]
            break
    if part is None:
        sys.exit("%s: no System V partition (flag 0x41) in the root sector" % path)
    u0 = bytearray(rd(part))
    if u0[0x10:0x14] == bytes.fromhex("46fc2700"):
        u0[0x10:0x14] = bytes.fromhex("4e714e71")
        u0[0x1fe:0x200] = b"\0\0"
        s = sum(struct.unpack(">256H", bytes(u0))) & 0xffff
        struct.pack_into(">H", u0, 0x1fe, (0x1234 - s) & 0xffff)
        f.seek(part * 512)
        f.write(u0)
        print("%s: U0boot no longer masks interrupts" % path)
    elif u0[0x10:0x14] != bytes.fromhex("4e714e71"):
        sys.exit("%s: not the U0boot this was made for" % path)
    vtoc = rd(part + 2)
    slices = [struct.unpack(">HHII", vtoc[72 + 12 * i:84 + 12 * i]) for i in range(16)]
    pick = struct.unpack(">I", vtoc[32:36])[0]
    boot = slices[pick] if pick else next((s for s in slices if s[0] == 1), None)
    if not boot:
        sys.exit("%s: no boot slice in the VTOC" % path)
    hsec = boot[2]                          # VTOC slice starts are absolute
    hdr = bytearray(rd(hsec))
    magic, count, addr = struct.unpack(">III", hdr[0:12])
    if magic != 0xABCDEFFF or addr != LOAD:
        sys.exit("%s: sector %d is not a loader header" % (path, hsec))
    loader = bytearray(rd(hsec + 1, count))
    at = ENTRY_AT - LOAD
    again = loader[at:at + 8] == entry_new(ORG)
    if again:
        del loader[ORG - LOAD:]                 # the code of an earlier patch
    elif loader[at:at + 8] != ENTRY_OLD:
        sys.exit("%s: not the loader this was made for (entry 0x%X: %s)" % (path, ENTRY_AT, loader[at:at + 8].hex()))
    new = bytearray(ORG - LOAD + len(code))
    new[:len(loader)] = loader
    new[ORG - LOAD:] = code
    new[at:at + 8] = entry_new(ORG)
    h = HEAP_AT - LOAD
    if struct.unpack(">I", new[h:h + 4])[0] not in (HEAP_OLD,) and not again:
        sys.exit("%s: the loader's heap pointer is not 0x%X" % (path, HEAP_OLD))
    struct.pack_into(">I", new, h, (syms["_end"] + 15) & ~15)
    n = (len(new) + 511) // 512
    if 1 + n > boot[3]:
        sys.exit("%s: the boot slice has %d sectors, the patched loader needs %d" % (path, boot[3], 1 + n))
    new += bytes(n * 512 - len(new))
    struct.pack_into(">I", hdr, 4, n)
    f.seek((hsec + 1) * 512)
    f.write(new)
    f.seek(hsec * 512)
    f.write(hdr)
    f.close()
    print("%s: loader %s for ACSI (%d -> %d sectors of a %d-sector boot slice)" % (path, "updated" if again else "patched", count, n, boot[3]))


main()
