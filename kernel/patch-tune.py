#!/usr/bin/env python3
"""patch-tune.py NAME FILE-IN FILE-OUT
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
"""
import sys

# name: (bytes before, old, new, bytes after)
PATCHES = {
    "ttram-first": (
        bytes.fromhex("2003c090b08366ff00000038b69066ff000000"),
        bytes.fromhex("18"), bytes.fromhex("04"),
        bytes.fromhex("228122084a8a"),
    ),
}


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
    if len(argv) != 4 or argv[1] not in PATCHES:
        sys.exit(__doc__.split("\n\n")[0])
    d = open(argv[2], "rb").read()
    at, done = find(d, argv[1])
    out = patch(d, argv[1])
    open(argv[3], "wb").write(out)
    print("%s: %s at file offset 0x%x" % (argv[3], argv[1], at))


if __name__ == "__main__":
    main(sys.argv)
