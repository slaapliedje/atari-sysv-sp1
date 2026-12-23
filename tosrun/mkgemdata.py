#!/usr/bin/env python3
"""mkgemdata.py EMUTOS - make gemdata.h from an EmuTOS source tree: the three
Atari system fonts, the alert icons and the VDI's fill patterns."""
import re, sys
E = sys.argv[1].rstrip("/") + "/"
def words(f, name):
    s = open(E + f, encoding="latin1").read()
    i = s.index(name); j = s.index("{", i); k = s.index("};", j)
    body = re.sub(r"/\*.*?\*/", "", s[j:k], flags=re.S)
    return [int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]+)", body)]
def arr(v, per, w):
    return "".join("\t" + ", ".join("0x%0*x" % (w, x) for x in v[i:i + per]) + ",\n" for i in range(0, len(v), per))
out = """/* gemdata.h - from EmuTOS (bios/fnt_st_*.c, aes/gem_rsc.c, vdi/vdi_fill.c),
 * Copyright (C) 2001-2024 The EmuTOS development team, GNU GPL version 2 or
 * later. Made by mkgemdata.py. A font is 256 characters, one byte a line,
 * top to bottom, the leftmost pixel in the top bit. */
"""
for name, f, w, h in (("font8x16", "8x16", 8, 16), ("font8x8", "8x8", 8, 8), ("font6x6", "6x6", 6, 6)):
    d = words("bios/fnt_st_%s.c" % f, "UWORD dat_table[")
    stride = len(d) // h
    rows = [b"".join(x.to_bytes(2, "big") for x in d[r * stride:(r + 1) * stride]) for r in range(h)]
    v = []
    for c in range(256):
        for r in range(h):
            b = 0
            for x in range(w):
                p = c * w + x
                if rows[r][p >> 3] >> (7 - (p & 7)) & 1:
                    b |= 0x80 >> x
            v.append(b)
    out += "static const unsigned char %s[256 * %d] = {\n%s};\n\n" % (name, h, arr(v, h, 2))
out += "static const unsigned short alert_icon[3][64] = {\n"
for n in range(3):
    b = words("aes/gem_rsc.c", "rs_bitblk%d[]" % n); assert len(b) == 64
    out += "\t{\n" + arr(b, 8, 4) + "\t},\n"
out += "};\n\n"
for n in ("DITHER", "OEMPAT", "HATCH0", "HATCH1"):
    out += "static const unsigned short %s[] = {\n%s};\n\n" % (n.lower(), arr(words("vdi/vdi_fill.c", "UWORD %s[" % n), 8, 4))
open("gemdata.h", "w").write(out)
