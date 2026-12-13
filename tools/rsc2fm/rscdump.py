#!/usr/bin/env python3
"""rscdump.py FILE.RSC: print every tree of a GEM resource file, one object a line."""
import sys, struct
d = open(sys.argv[1], 'rb').read()
h = struct.unpack('>18H', d[:36])
TYPES = {20:'BOX',21:'TEXT',22:'BOXTEXT',23:'IMAGE',24:'USERDEF',25:'IBOX',26:'BUTTON',27:'BOXCHAR',
         28:'STRING',29:'FTEXT',30:'FBOXTEXT',31:'ICON',32:'TITLE',33:'CICON'}
def cstr(o): return d[o:d.index(b'\0', o)].decode('latin1')
print('vrsn %d objects %d trees %d ted %d ib %d bb %d frstr %d frimg %d size %d' % (h[0], h[10], h[11], h[12], h[13], h[14], h[15], h[16], h[17]))
for t in range(h[11]):
    root = struct.unpack('>I', d[h[9]+4*t:h[9]+4*t+4])[0]
    print('tree %d at %#x' % (t, root))
    i = 0
    while True:
        o = root + 24*i
        nx, hd, tl, ty, fl, st, sp, x, y, w, hh = struct.unpack('>3hHHHI4H', d[o:o+24])
        tt = ty & 0xff
        txt = ''
        if tt in (21,22,29,30): txt = repr(cstr(struct.unpack('>I', d[sp:sp+4])[0]))
        elif tt in (26,28,32): txt = repr(cstr(sp))
        elif tt in (20,25,27): txt = 'spec=%08x' % sp
        print('  %2d next %2d head %2d tail %2d %-8s ext %3d flags %04x state %04x  %4x,%4x %4x x %4x %s' % (i, nx, hd, tl, TYPES.get(tt, tt), ty >> 8, fl, st, x, y, w, hh, txt))
        if fl & 0x20: break
        i += 1
for s in range(h[15]):
    off = struct.unpack('>I', d[h[5]+4*s:h[5]+4*s+4])[0]
    print('free string %d: %r' % (s, cstr(off)))
