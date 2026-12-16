#!/usr/bin/env python3
"""patch-ttram.py KERNEL-IN KERNEL-OUT [PLATFORM-IN PLATFORM-OUT [MB]]
patch-ttram.py --linked UNIX-IN UNIX-OUT [MB]

Lift ASV's ~128 MB RAM ceiling: the page structures move from ST-RAM to
TT-RAM, and (optionally) the TT-RAM probe limit is raised.

--linked patches a kernel the two objects are already linked into: the
loader's mini kernel /stand/mUNIX, which relinks unix at boot and is never
relinked itself, so it keeps the ceiling (with 256 MB of TT-RAM it panics
before the relink writes anything, and every boot relinks again). kvm_init's
range is found by its bytes with the five relocated addresses masked, and
pdesc by the symbol table; the same 92 bytes go in, the addresses stay.

Why there is a ceiling: kvm_init (in /boot/KERNEL) carves the per-page
structures - 80 bytes a page, plus the page hash - out of physical memory
right after the kernel, which is in ST-RAM, maps them with sptalloc, and
panics ("page accounting (nextfree ...)") when they don't end inside the
4 MB of ST-RAM. That is ~21 KB of ST-RAM per MB of RAM: 128 MB was the
most a 4 MB TT could boot. (sptalloc's virtual space, the 4 MB kvseg,
would have been the next limit, at ~200 MB.)

The patch (92 bytes of kvm_init, same size, every relocation left where it
was): the structures go at the start of TT-RAM instead, and pdesc[1] - the
TT-RAM segment - is moved up past them so they are never handed out as
free pages. The kernel reaches them through TT0, which the start-up code
sets to map 0-1 GB one to one for all supervisor accesses (cacheable),
so no sptalloc and no kvseg space is needed. The ST-RAM they used to take
(~1.5-5 MB) stays free for what only ST-RAM can do: DMA buffers, video.
Needs TT-RAM (pdesc[1]) bigger than the structures: fine on any TT that
has TT-RAM; a TT without it must keep the stock KERNEL.

  kvm_init+0x392 (unix 0x1807e)      was                 now
    bra.w  PREP                      clrl -(sp) ...      (arguments gone)
    nop x3                           ...
    movel  #sptalloc,d0              jsr sptalloc        (keeps the reloc)
    movel  d1,d6                     movel d0,d6         d6 = TT-RAM start
    ...page_hash = d6 + n*80 (unchanged)...
    bra.s  L%75                      addl d2,d5          no ST-RAM taken,
                                                         no ST-RAM check
  PREP:
    lea    pdesc,a0                  (the same lea, same reloc)
    movel  a0@(28),d1                ; pdesc[1].start
    movel  d2,d0 ; lsll #8,#4,d0     ; the structures' pages -> bytes
    addl   d0,a0@(28)                ; TT-RAM segment starts after them
    subl   d0,a0@(32)                ; ... and is that much shorter
    bra.w  back to "movel d1,d6"
    nop x4, then the old (now unreachable) panic call

PLATFORM: pdesc[1]'s second word is the TT-RAM probe limit (as
patch-asv-image.py --ttram-cap sets it in whole images). MB: the new
limit; the default 256 is the most TT-RAM a TT takes. memsize, which
probes up to that limit, also gets a check that what answers is memory
(see MEMSIZE below): a board with less than the limit is sized right.

Every changed byte is checked against the original first, and so is every
relocation in the patched range: a different KERNEL or PLATFORM is
refused, not damaged.
"""
import struct
import sys

KVM = 0x15900                  # kvm_init in UE12's /boot/KERNEL .text (the
                               # symbol table is read first: 1.1-06 has it
                               # at 0x17470 with the same code)
AT_IN_KVM = 0x392              # the patched range in kvm_init: 92 bytes

OLD = bytes.fromhex(
    "42a7 2f05 4878 0001 2f02 4eb9 0000 0000"   # push args, jsr sptalloc
    "2c00 43f2 ac00 2009 e980 d086 23c0 0000"   # d6 = va; page_hash =
    "0000 da82 41f9 0000 0000 2010 d0a8 0004"   # d5 += pages; pdesc[0]
    "0680 0000 0fff 720c e2a8 defc 0010 b085"   # end in pages vs d5
    "62ff 0000 001a 2f05 4879 0000 0000 4878"   # bhi ok; panic(...)
    "0003 4eb9 0000 0000 defc 000c")
NEW = bytes.fromhex(
    "6000 0022 4e71 4e71 4e71 203c 0000 0000"   # bra PREP; movel #sptalloc
    "2c01 43f2 ac00 2009 e980 d086 23c0 0000"   # d6 = d1; page_hash (same)
    "0000 6038 41f9 0000 0000 2228 001c 2002"   # bra.s out; PREP: lea pdesc
    "e188 e988 d1a8 001c 91a8 0020 6000 ffd2"   # bytes; move pdesc[1]; back
    "4e71 4e71 4e71 4e71 4879 0000 0000 4878"   # nop; (dead) panic call
    "0003 4eb9 0000 0000 defc 000c")
# relocations in the range, relative to AT: kept at these offsets
RELOCS = {0x0c: "sptalloc", 0x1e: "page_hash", 0x26: "pdesc",
          0x4a: "panic string", 0x54: "cmn_err"}

PDESC = 0x0c                   # pdesc in PLATFORM's .data
TT_ENTRY = PDESC + 28          # pdesc[1]: start, limit, flags, ...


def sections(d):
    """(name, type, offset, size, link, info) of every section"""
    shoff, = struct.unpack(">I", d[0x20:0x24])
    shentsize, shnum, shstrndx = struct.unpack(">HHH", d[0x2e:0x34])
    raw = [struct.unpack(">IIIIIIIIII", d[shoff + i * shentsize:
                                         shoff + (i + 1) * shentsize])
           for i in range(shnum)]
    stroff = raw[shstrndx][4]
    out = []
    for s in raw:
        name = d[stroff + s[0]:d.index(b"\0", stroff + s[0])].decode()
        out.append((name, s[1], s[4], s[5], s[6], s[7]))
    return out


def text_and_relocs(d, want):
    secs = sections(d)
    idx = [i for i, s in enumerate(secs) if s[0] == want][0]
    rel = [s for s in secs if s[1] == 4 and s[5] == idx]   # SHT_RELA for it
    offs = []
    for s in rel:
        for i in range(0, s[3], 12):
            offs.append(struct.unpack(">I", d[s[2] + i:s[2] + i + 4])[0])
    return secs[idx][2], offs


def symbol(d, name):
    """the value of symbol NAME from .symtab, or None"""
    secs = sections(d)
    for s in secs:
        if s[1] != 2:                     # SHT_SYMTAB
            continue
        strtab = secs[s[4]][2]
        for i in range(0, s[3], 16):
            st_name, st_value = struct.unpack(">II", d[s[2] + i:s[2] + i + 8])
            if d[strtab + st_name:d.index(b"\0", strtab + st_name)] == name.encode():
                return st_value
    return None


def file_offset(d, vaddr):
    """the file offset of virtual address VADDR (in a loaded section)"""
    shoff, = struct.unpack(">I", d[0x20:0x24])
    shentsize, shnum = struct.unpack(">HH", d[0x2e:0x32])
    for i in range(shnum):
        s = struct.unpack(">IIIIIIIIII", d[shoff + i * shentsize:shoff + (i + 1) * shentsize])
        if s[1] != 8 and s[3] <= vaddr < s[3] + s[5] and s[2] & 2:   # not NOBITS, SHF_ALLOC
            return s[4] + vaddr - s[3]
    sys.exit("virtual address 0x%x is in no loaded section" % vaddr)


def patch_linked(src, dst, mb):
    """a linked kernel (mUNIX): kvm_init's bytes found with the relocated
    addresses masked, pdesc[1] through the symbol table"""
    d = bytearray(open(src, "rb").read())
    if d[:4] != b"\x7fELF" or struct.unpack(">H", d[16:18])[0] != 2:
        sys.exit("%s: not a linked ELF kernel" % src)
    slots = sorted(RELOCS)
    hits = [o for o in range(len(d) - len(OLD))
            if all(d[o + a:o + b] == OLD[a:b] for a, b in
                   zip([0] + [r + 4 for r in slots], slots + [len(OLD)]))]
    if len(hits) != 1:
        done = [o for o in range(len(d) - len(NEW))
                if all(d[o + a:o + b] == NEW[a:b] for a, b in
                       zip([0] + [r + 4 for r in slots], slots + [len(NEW)]))]
        if len(done) == 1:
            sys.exit("%s: already patched" % src)
        sys.exit("%s: kvm_init's range found %d times, expected once" % (src, len(hits)))
    o = hits[0]
    want = {"sptalloc": 0x0c, "page_hash": 0x1e, "pdesc": 0x26, "cmn_err": 0x54}
    for name, r in want.items():
        v = struct.unpack(">I", d[o + r:o + r + 4])[0]
        if symbol(d, name) != v:
            sys.exit("%s: the address at kvm_init's %s slot is 0x%x, the symbol is %s"
                     % (src, name, v, symbol(d, name)))
    new = bytearray(NEW)
    for r in slots:
        new[r:r + 4] = d[o + r:o + r + 4]
    d[o:o + len(new)] = new
    print("kvm_init's page structures now go to TT-RAM (file offset 0x%x, %d bytes)" % (o, len(new)))
    pdesc = symbol(d, "pdesc")
    if pdesc is None:
        sys.exit("%s: no pdesc symbol" % src)
    e = file_offset(d, pdesc + 28)
    start, limit, flags = struct.unpack(">III", d[e:e + 12])
    if start != 0x01000000 or flags != 0xA0000000:
        sys.exit("%s: pdesc[1] is not the TT-RAM entry (%08x %08x %08x)" % (src, start, limit, flags))
    d[e + 4:e + 8] = struct.pack(">I", mb << 20)
    print("pdesc[1]: TT-RAM limit %d MB -> %d MB" % (limit >> 20, mb))
    open(dst, "wb").write(d)


def patch_kernel(src, dst):
    d = bytearray(open(src, "rb").read())
    if d[:4] != b"\x7fELF":
        sys.exit("%s: not an ELF object" % src)
    text, relocs = text_and_relocs(d, ".text")
    kvm = symbol(d, "kvm_init")
    if kvm is None:
        kvm = KVM
    AT = kvm + AT_IN_KVM
    o = text + AT
    # the five relocation slots may hold an addend (1.1-06's object keeps
    # the panic string's offset in place): compare around them, keep them
    slots = sorted(RELOCS)
    spans = list(zip([0] + [r + 4 for r in slots], slots + [len(OLD)]))
    same = lambda pat: all(d[o + a:o + b] == pat[a:b] for a, b in spans)
    if not same(OLD):
        if same(NEW):
            sys.exit("%s: already patched" % src)
        sys.exit("%s: not the KERNEL this was made for (kvm_init 0x%x, +0x392 "
                 "reads %s)" % (src, kvm, d[o:o + 16].hex()))
    inside = sorted(r - AT for r in relocs if AT <= r < AT + len(OLD))
    if inside != sorted(RELOCS):
        sys.exit("%s: relocations in the range are at %s, expected %s"
                 % (src, [hex(x) for x in inside],
                    [hex(x) for x in sorted(RELOCS)]))
    new = bytearray(NEW)
    for r in slots:
        new[r:r + 4] = d[o + r:o + r + 4]
    d[o:o + len(new)] = new
    open(dst, "wb").write(d)
    print("KERNEL: kvm_init's page structures now go to TT-RAM "
          "(kvm_init 0x%x, file 0x%x, %d bytes)" % (kvm, o, len(NEW)))


def patch_platform(src, dst, mb):
    d = bytearray(open(src, "rb").read())
    data, _ = text_and_relocs(d, ".data")
    o = data + TT_ENTRY
    start, limit, flags = struct.unpack(">III", d[o:o + 12])
    if start != 0x01000000 or flags != 0xA0000000:
        sys.exit("%s: pdesc[1] is not the TT-RAM entry (%08x %08x %08x)"
                 % (src, start, limit, flags))
    d[o + 4:o + 8] = struct.pack(">I", mb << 20)
    open(dst, "wb").write(d)
    print("PLATFORM: TT-RAM limit %d MB -> %d MB" % (limit >> 20, mb))


# --- memsize: the TT-RAM probe checks that what it found is memory ----------
#
# memsize (the first function of /boot/PLATFORM) sizes each pdesc segment by
# reading one byte in every 4 KB until a read bus-errors or the limit is
# reached.  An address that answers without being memory - a board that
# decodes more than it carries, so the top repeats lower memory or floats -
# counts as RAM: a 128 MB Storm came out as 160-170 MB and the system hung.
# Added after that loop, for a segment at or above 16 MB (TT-RAM, where
# nothing lives yet; ST-RAM holds the running kernel and is left alone):
#   from the top found down to the start, each page's own address is
#   written into its first long word; then from the start up, the first
#   page that does not read its own address back ends the memory.
# Written downwards, a page that repeats a lower one is overwritten by the
# real one's address later, and a floating bus cannot hold a different
# value for every page; read upwards, the real pages all pass.
# The code goes where memsize's three T_memsize debugging printfs were
# (never run: T_memsize is 0), reached by a branch in place of the
# "movel fp@(-12),d0" after the loop.  In the object their nine relocations
# are taken out of .rela.text; a linked kernel has none.
# (offset in memsize, the stock bytes, the new bytes)
MEMSIZE = [
    (0x00a, "4ab90000000067ff000000162f2e00084879000000484eb900000000504f",
            "601c90fc10002088b1c962f6600000564e714e714e714e714e714e714e71"),
    (0x06c, "4ab90000000067ff000000182f032f0248790000005f4eb900000000defc000c",
            "601eb1eefff4640ab1d06606d0fc100060f02d48fff4202efff4600000864e71"),
    (0x10a, "202efff4",
            "60000022"),
    (0x12c, "4ab90000000067ff0000001a2f2b00042f134879000000754eb900000000defc000c",
            "6020226effdc206efff4b3fc010000006500ff446000fed04e714e714e714e714e71"),
]
MEMSIZE_SLOTS = (0x0c, 0x1c, 0x22, 0x6e, 0x7e, 0x84, 0x12e, 0x140, 0x146)


def _memsize_state(d, base, where):
    """'old' or 'new': which of MEMSIZE's bytes are at BASE (the relocated
    slots, which hold addresses or addends, are not compared)"""
    def same(col):
        for off, *hexes in MEMSIZE:
            want = bytes.fromhex(hexes[col])
            for i in range(len(want)):
                if col == 0 and any(s <= off + i < s + 4 for s in MEMSIZE_SLOTS):
                    continue
                if d[base + off + i] != want[i]:
                    return False
        return True
    if same(0):
        return "old"
    if same(1):
        return "new"
    sys.exit("%s: memsize is not the one this was made for (reads %s)"
             % (where, d[base:base + 16].hex()))


def _memsize_write(d, base):
    for off, _, new in MEMSIZE:
        new = bytes.fromhex(new)
        d[base + off:base + off + len(new)] = new


def patch_memsize_linked(src, dst):
    """the probe's check in a linked kernel (/stand/unix, /stand/mUNIX)"""
    d = bytearray(open(src, "rb").read())
    if d[:4] != b"ELF" or struct.unpack(">H", d[16:18])[0] != 2:
        sys.exit("%s: not a linked ELF kernel" % src)
    m = symbol(d, "memsize")
    if m is None:
        sys.exit("%s: no memsize symbol" % src)
    o = file_offset(d, m)
    if _memsize_state(d, o, src) == "new":
        sys.exit("%s: already patched" % src)
    _memsize_write(d, o)
    open(dst, "wb").write(d)
    print("memsize (0x%x): the TT-RAM it finds is now written and read back" % m)


def patch_memsize_object(src, dst):
    """the same in /boot/PLATFORM, the object the kernel is relinked from"""
    d = bytearray(open(src, "rb").read())
    if d[:4] != b"ELF" or struct.unpack(">H", d[16:18])[0] != 1:
        sys.exit("%s: not an ELF object" % src)
    m = symbol(d, "memsize")
    if m is None:
        sys.exit("%s: no memsize symbol" % src)
    text, relocs = text_and_relocs(d, ".text")
    o = text + m
    if _memsize_state(d, o, src) == "new":
        sys.exit("%s: already patched" % src)
    inside = sorted(r - m for r in relocs if any(
        off <= r - m < off + len(old) // 2 for off, old, _ in MEMSIZE))
    if inside != sorted(MEMSIZE_SLOTS):
        sys.exit("%s: relocations in memsize's debugging code are at %s, expected %s"
                 % (src, [hex(x) for x in inside], [hex(x) for x in MEMSIZE_SLOTS]))
    # .rela.text without those nine entries: the rest moved up, the
    # section that much shorter (the file keeps its size)
    shoff, = struct.unpack(">I", d[0x20:0x24])
    shentsize, shnum = struct.unpack(">HH", d[0x2e:0x32])
    secs = sections(d)
    tidx = [i for i, s in enumerate(secs) if s[0] == ".text"][0]
    gone = 0
    for i, s in enumerate(secs):
        if s[1] != 4 or s[5] != tidx:
            continue
        keep = bytearray()
        for e in range(0, s[3], 12):
            ent = d[s[2] + e:s[2] + e + 12]
            if struct.unpack(">I", ent[:4])[0] - m in MEMSIZE_SLOTS:
                gone += 1
            else:
                keep += ent
        d[s[2]:s[2] + s[3]] = keep + bytes(s[3] - len(keep))
        h = shoff + i * shentsize
        d[h + 20:h + 24] = struct.pack(">I", len(keep))
    if gone != len(MEMSIZE_SLOTS):
        sys.exit("%s: %d relocation entries removed, expected %d" % (src, gone, len(MEMSIZE_SLOTS)))
    _memsize_write(d, o)
    open(dst, "wb").write(d)
    print("PLATFORM: memsize's TT-RAM is now written and read back (%d relocations removed)" % gone)


if __name__ == "__main__":
    a = sys.argv[1:]
    if a and a[0] == "--linked":
        if len(a) not in (3, 4):
            sys.exit(__doc__.split("\n\n")[0])
        mb = int(a[3]) if len(a) == 4 else 256
        if not 16 <= mb <= 256:
            sys.exit("TT-RAM limit: 16..256 MB")
        patch_linked(a[1], a[2], mb)
        patch_memsize_linked(a[2], a[2])
        sys.exit(0)
    if len(a) not in (2, 4, 5):
        sys.exit(__doc__.split("\n\n")[0])
    patch_kernel(a[0], a[1])
    if len(a) >= 4:
        mb = int(a[4]) if len(a) == 5 else 256
        if not 16 <= mb <= 256:
            sys.exit("TT-RAM limit: 16..256 MB")
        patch_platform(a[2], a[3], mb)
        patch_memsize_object(a[3], a[3])
