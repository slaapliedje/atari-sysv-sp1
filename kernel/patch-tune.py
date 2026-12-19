#!/usr/bin/env python3
"""patch-tune.py NAME FILE-IN FILE-OUT
patch-tune.py loader-wait SECONDS IMAGE-IN IMAGE-OUT
patch-tune.py --list

Small speed-ups for the ASV kernel: each is a few bytes, found by the code
around them (no relocation is in any of the ranges), so the same patch
goes into the object the kernel is linked from (/boot/KERNEL) and into the
kernels already linked (/stand/unix, the loader's /stand/mUNIX). A file
whose bytes are not the ones expected is refused, not changed.

ttram-first
    The kernel has two page pools: ST-RAM (attributes 0xC0000000: memory,
    and DMA can reach it) and TT-RAM (0xA0000000). page_acc_get() asks
    pool_scan() for the pools that can serve a request and takes pages from
    them in the order given. pool_scan() puts a pool whose attributes are
    exactly the request's at the head of that list and appends every other
    pool that will do - in table order, ST-RAM first. So the ordinary
    request (0x80000000, any memory) drains ST-RAM before it touches
    TT-RAM, and everything started at boot - init, the X server, the
    shells - lives in ST-RAM, which a TT's 68030 reads several times
    slower than TT-RAM. It also leaves nothing for what only ST-RAM can
    do (DMA buffers).

    The patch makes the "append" branch fall into the "put at the head"
    code: the branch's displacement goes from 0x18 to 4, one byte. Pools
    then come out in reverse table order - TT-RAM, then ST-RAM - for the
    ordinary request. A DMA request (0xC0000000) only ever matched the
    ST-RAM pool and still gets it. One byte, so it can also be written
    into a running kernel through /dev/kmem with nothing half-changed.

        pool_scan+0x92   cmpl  (a0),d3         exactly the request?
        pool_scan+0x94   bne.l +0x18  ->  bne.l +4   (the next instruction)
        pool_scan+0x9a   movel d1,(a1) ...     pool goes to the head

    (After a description by Theiman on atari-forum.com, who found the
    allocation order and measured it on a real TT.)

ldterm-512
    The terminal line discipline (object /boot/LDTERM) cuts what a program
    writes to a terminal into blocks of 64 bytes (OBSIZE), each allocated,
    queued and sent down on its own. ldtermwput() passes the size to
    ldterm_output_msg(), which allocates blocks of that size and nothing
    else, so the one operand can simply be larger: 512. Screens of text
    (ls -l, a pager, an editor's redraw) then take an eighth of the
    blocks.

        ldtermwput+0x23e   pea 0x40  ->  pea 0x200
        ...                jsr ldterm_output_msg

    (Theiman's finding as well.)

loader-wait
    Not in the kernel: the boot loader, in the first blocks of the disk,
    waits 20 seconds for a key before it loads the kernel. The count is a
    long in the loader's data (20, right before the 0x8000 it reads next
    to it); the low byte is changed. With 0 the loader does not wait.
"""
import sys

# name: (bytes before, old, new, bytes after)
PATCHES = {
    "ttram-first": (
        bytes.fromhex("2003c090b08366ff00000038b69066ff000000"),
        bytes.fromhex("18"), bytes.fromhex("04"),
        bytes.fromhex("228122084a8a"),
    ),
    "ldterm-512": (
        bytes.fromhex("66ff0000001c082a0002001367ff00000032082a0001001367ff0000002642a74878"),
        bytes.fromhex("0040"), bytes.fromhex("0200"),
        bytes.fromhex("2f0a42a72f0c2f0d4eb9"),
    ),
}

# the object in /boot each patch is in (the linked kernels have them all)
OBJECTS = {"ttram-first": "KERNEL", "ldterm-512": "LDTERM"}

# the loader's data around its key wait: ..., 1, WAIT, 0x8000
LOADER_BEFORE = bytes(8) + bytes.fromhex("00000001") + bytes(3)
LOADER_AFTER = bytes.fromhex("00008000")
LOADER_AREA = 0x19000           # the loader is in front of the first partition


def loader_wait(d, seconds):
    """(the bytes of D with the loader waiting SECONDS, offset, seconds before)

    D is the start of a disk image, LOADER_AREA bytes or more."""
    if not 0 <= seconds <= 255:
        sys.exit("loader-wait: 0 to 255 seconds")
    area = d[:LOADER_AREA]
    hits = []
    at = area.find(LOADER_BEFORE)
    while at >= 0:
        o = at + len(LOADER_BEFORE)
        if area[o + 1:o + 1 + len(LOADER_AFTER)] == LOADER_AFTER:
            hits.append(o)
        at = area.find(LOADER_BEFORE, at + 1)
    if len(hits) != 1:
        sys.exit("loader-wait: the loader's wait was found %d times, not once" % len(hits))
    o = hits[0]
    return d[:o] + bytes([seconds]) + d[o + 1:], o, d[o]


def find(d, name):
    """(offset of the bytes to change, already patched?)"""
    before, old, new, after = PATCHES[name]
    hits = []
    for body, done in ((old, False), (new, True)):
        pat = before + body + after
        at = d.find(pat)
        while at >= 0:
            hits.append((at + len(before), done))
            at = d.find(pat, at + 1)
    if len(hits) != 1:
        sys.exit("%s: the code to patch was found %d times, not once" % (name, len(hits)))
    return hits[0]


def patch(d, name):
    """the patched bytes of D; SystemExit("... already patched") if they are"""
    at, done = find(d, name)
    if done:
        sys.exit("%s: already patched" % name)
    new = PATCHES[name][2]
    return d[:at] + new + d[at + len(new):]


def main(argv):
    if argv[1:] == ["--list"]:
        print("\n".join(sorted(PATCHES)))
        return
    if len(argv) == 5 and argv[1] == "loader-wait":
        d = open(argv[3], "rb").read()
        out, at, was = loader_wait(d, int(argv[2]))
        open(argv[4], "wb").write(out)
        print("%s: loader waits %s s (was %d) at offset 0x%x" % (argv[4], argv[2], was, at))
        return
    if len(argv) != 4 or argv[1] not in PATCHES:
        sys.exit(__doc__.split("\n\n")[0])
    d = open(argv[2], "rb").read()
    at, done = find(d, argv[1])
    out = patch(d, argv[1])
    open(argv[3], "wb").write(out)
    print("%s: %s at file offset 0x%x" % (argv[3], argv[1], at))


if __name__ == "__main__":
    main(sys.argv)
