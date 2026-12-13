#!/usr/bin/env python3
# rsc2fm - GEM resource files (.RSC) to FaceMaker interfaces (.fm) for
# Atari System V's GEM porting kit (FaceMaker, Motif and AtariLib).
# Copyright (C) 2026 the sp1 authors.  GPL version 2 or later.
"""usage: rsc2fm.py [options] FILE.RSC [NAMES] > FILE.fm

Turns every tree of a GEM resource file into FaceMaker widgets that ASV's
libFm.so loads at run time:

  menu tree   an ApplicationShell with a Motif menu bar (titles, items,
              separators, accelerators from the item text such as "^Q",
              CHECKED items as toggles) over an XmDrawingArea work area;
              every item calls the Face function given by --menu-function
              (RscMenu by default) with the item's widget
  dialog      a popup TopLevelShell.  Exit and touch-exit buttons call
              the Face function given by --exit-function (RscExit) with
              their widget and object index, then hide the dialog and
              Return(), so after FmPopupAndWait(shell) the program has
              what form_do() gave it.  (The string FmPopupAndWait itself
              returns is not safe to keep: it points into FaceMaker's
              own buffers.)  Radio buttons
              become a radio box, other selectable buttons toggles,
              editable fields text fields, boxes frames, images and icons
              X bitmaps
  alert       every free string of form_alert's "[icon][text][buttons]"
              shape becomes an XmMessageBox popup; its buttons call the
              exit function with 1, 2 or 3, the button number
              form_alert() returned

NAMES is the editor's names file: a C header (.H, as RCS writes it) or a
.DFN.  Without one, widgets are named after their tree and object number.
Widgets that a program reads or sets get an active value NAMEAV.
--header writes a C header with the shell, object and string names.

Runs on a modern host (Python 3), not on ASV."""
import sys, os, re, struct, argparse

TYPES = {20: 'BOX', 21: 'TEXT', 22: 'BOXTEXT', 23: 'IMAGE', 24: 'USERDEF',
         25: 'IBOX', 26: 'BUTTON', 27: 'BOXCHAR', 28: 'STRING', 29: 'FTEXT',
         30: 'FBOXTEXT', 31: 'ICON', 32: 'TITLE', 33: 'CICON'}
# ob_flags
SELECTABLE, DEFAULT, EXIT, EDITABLE, RBUTTON, LASTOB, TOUCHEXIT, HIDETREE = \
    1, 2, 4, 8, 16, 32, 64, 128
# ob_state
SELECTED, CROSSED, CHECKED, DISABLED, OUTLINED, SHADOWED = 1, 2, 4, 8, 16, 32

# The Atari ST character set above 127, as far as ISO 8859-1 has it
ATARI = dict(zip(range(0x80, 0x100), (
    'ÇüéâäàåçêëèïîìÄÅ'
    'ÉæÆôöòûùÿÖÜ¢£¥ßƒ'
    'áíóúñÑªº¿⌐¬½¼¡«»'
    'ãõØøœŒÀÃÕ¨´†¶©®™'
    'ĳĲאבגדהוזחטיכלמנ'
    'סעפצקרשתןךםףץ§∧∞'
    'αβΓπΣσµτΦΘΩδ∮φ∈∩'
    '≡±≥≤⌠⌡÷≈°•·√ⁿ²³¯')))


class Rsc:
    def __init__(s, data):
        s.d = data
        h = struct.unpack('>18H', data[:36])
        s.vrsn, s.o_frstr, s.o_trindex = h[0], h[5], h[9]
        s.ntree, s.nstring = h[11], h[15]
        if s.vrsn & 4:              # AES 3.30 format: colour icons
            s.ctable = None         # their mono half is read like ICONBLKs
    def long(s, o): return struct.unpack('>I', s.d[o:o + 4])[0]
    def word(s, o): return struct.unpack('>h', s.d[o:o + 2])[0]
    def cstr(s, o):
        if o in (0, 0xffffffff) or o >= len(s.d): return ''
        e = s.d.find(b'\0', o)
        return ''.join(ATARI.get(b, chr(b)) for b in s.d[o:e if e >= 0 else len(s.d)])
    def tree_root(s, t): return s.long(s.o_trindex + 4 * t)
    def obj(s, t, i):
        o = s.tree_root(t) + 24 * i
        nx, hd, tl, ty, fl, st, sp, x, y, w, h = struct.unpack('>3hHHHI4H', s.d[o:o + 24])
        return dict(i=i, next=nx, head=hd, tail=tl, type=ty & 0xff, ext=ty >> 8,
                    flags=fl, state=st, spec=sp, rx=x, ry=y, rw=w, rh=h)
    def objects(s, t):
        out, i = [], 0
        while True:
            o = s.obj(t, i); out.append(o)
            if o['flags'] & LASTOB or i > 2000: return out
            i += 1
    def children(s, objs, i):
        c, out = objs[i]['head'], []
        while c not in (-1, i) and len(out) < 2000:
            out.append(objs[c]); c = objs[c]['next']
        return out
    def ted(s, o):              # TEDINFO: text, template, valid, font, just, colour
        sp = o['spec']
        pt, ptm, pv, font, _, just, colr, _, thick = struct.unpack('>3I5hh', s.d[sp:sp + 24])[:9] \
            if sp + 28 <= len(s.d) else (0, 0, 0, 3, 0, 0, 0, 0, 0)
        return dict(text=s.cstr(pt), tmpl=s.cstr(ptm), valid=s.cstr(pv), font=font, just=just, thick=thick)
    def bitblk(s, off):         # -> (width in pixels, height, rows of bits as bytes)
        pd, wb, h, x, y, col = struct.unpack('>I5h', s.d[off:off + 14])
        return wb * 8, h, s.d[pd:pd + wb * h], wb
    def iconblk(s, off):
        pm, pd, pt, ch, xc, yc, xi, yi, wi, hi, xt, yt, wt, ht = struct.unpack('>3I11h', s.d[off:off + 34])
        wb = (wi + 15) // 16 * 2
        return dict(w=wi, h=hi, data=s.d[pd:pd + wb * hi], mask=s.d[pm:pm + wb * hi], wb=wb,
                    text=s.cstr(pt), xi=xi, yi=yi, xt=xt, yt=yt, wt=wt, ht=ht)
    def free_strings(s):
        return [s.cstr(s.long(s.o_frstr + 4 * i)) for i in range(s.nstring)]


def read_names(path, rsc):
    """-> ({tree: name}, {(tree, obj): name}, {string index: name})"""
    trees, objs, strings = {}, {}, {}
    if not path: return trees, objs, strings
    data = open(path, 'rb').read()
    if path.lower().endswith('.dfn'):
        # RCS .DFN: a little-endian count, then 14-byte records: object,
        # tree, kind (0 object, 1 or 3 dialog, 2 menu, 4 alert, 5 free
        # string, 6 free image), a byte that is 1 for an object, 10-byte name
        n = struct.unpack('<H', data[:2])[0]
        def ok(r):
            return (len(r) == 14 and r[3] in (0, 1) and r[2] < 16 and
                    re.match(rb'[A-Za-z_][A-Za-z0-9_]*\0', r[4:]) is not None)
        pos = 2
        for k in range(n):
            r = data[pos:pos + 14]
            if len(r) < 14: r = r + bytes(14 - len(r))   # a file cut short: its last name
            if not ok(r):
                # a file that went through a CR LF to LF conversion has lost
                # every 0x0D byte: an object or tree number of 13
                for at in range(4):
                    r2 = (r[:at] + b'\r' + r[at:])[:14]
                    if ok(r2):
                        r = r2; pos -= 1; break
                else:
                    break
            pos += 14
            ob, tr, kind, isobj = r[0], r[1], r[2], r[3]
            name = r[4:14].split(b'\0')[0].decode('latin1')
            if isobj: objs[(tr, ob)] = name
            elif kind in (4, 5): strings[ob] = name
            elif kind in (1, 2, 3): trees[ob] = name
        return trees, objs, strings
    # a C header.  RCS: "#define NAME n /* TREE */", "/* OBJECT in TREE #t */",
    # "/* FREE STRING */", "/* ALERT */"; other editors put the objects
    # after their tree's #define with no comment
    defs = []
    for l in data.decode('latin1').splitlines():
        m = re.match(r'\s*#\s*define\s+(\w+)\s+(-?\d+)\s*(?:/\*\s*(.*?)\s*\*/)?', l)
        if m: defs.append((m.group(1), int(m.group(2)), m.group(3) or ''))
    # trees first: "/* TREE */", "/* FORM */", "/* MENU */"... (any language
    # writes TREE or the kind as the whole comment)
    for name, val, com in defs:
        cu = com.strip().upper()     # also "Menuebaum", "Dialogbaum"
        if ' IN ' not in ' %s ' % cu and re.search(r'(TREE|FORM|DIALOG|MENU|BAUM|ARBRE|ALBERO|ARBOL)', cu):
            trees[val] = name
    byname = {n: t for t, n in trees.items()}
    last = None
    for name, val, com in defs:
        cu = com.upper()
        mt = re.search(r'TREE\s*#\s*(\d+)', cu)
        mn = re.search(r'\bIN\s+\w+\s+#?\s*(\w+)\s*$', com.strip(), re.I)   # "in Baum ADMENU"
        if val in trees and trees[val] == name:
            last = val
        elif mt: objs[(int(mt.group(1)), val)] = name
        elif mn and (mn.group(1) in byname or mn.group(1).isdigit()):
            t = byname.get(mn.group(1), None)
            objs[(t if t is not None else int(mn.group(1)), val)] = name
        elif re.search(r'STRING|ALERT|IMAGE', cu): strings[val] = name
        elif last is not None: objs[(last, val)] = name
    return trees, objs, strings


class Out:
    def __init__(s): s.lines = []
    def p(s, n, t): s.lines.append('    ' * n + t)
    def widget(s, n, cls, name, res, flags=('mapped',), av=None, children=None):
        s.p(n, 'widget %s {' % cls)
        if flags:
            s.p(n + 1, 'flag {')
            for f in flags: s.p(n + 2, f)
            s.p(n + 1, '}')
        if av:
            s.p(n + 1, 'activevalue {'); s.p(n + 2, 'name = %s' % av[0])
            s.p(n + 2, 'get = %s' % av[1])
            if av[2]: s.p(n + 2, 'set = %s' % av[2])
            s.p(n + 1, '}')
        s.p(n + 1, 'resources {')
        for k, v in res: s.p(n + 2, '%s = %s' % (k, v))
        s.p(n + 1, '}')
        if children is not None:
            s.p(n + 1, 'children {'); children(n + 2); s.p(n + 1, '}')
        s.p(n, '} %s' % name)


def esc(t):
    """a resource value: FaceMaker reads to the end of the line, backslash
    escapes; keep the value on one line"""
    return t.replace('\\', '\\\\').replace('\n', '\\n')


ACCEL = re.compile(r'\s+(\^|Ctrl[-+ ]?|Control[-+ ]?|\x07|Alt[-+ ]?|Alternate[-+ ]?)([A-Za-z0-9])\s*$')
FKEY = re.compile(r'\s+(F\d{1,2}|Esc|Help|Undo|Del|Tab)\s*$', re.I)


class Conv:
    def __init__(s, rsc, names, a):
        s.r, s.a = rsc, a
        s.trees, s.objnames, s.strnames = names
        s.cw, s.ch = a.cell
        s.out = Out()
        s.header = []
        s.bitmaps = {}
        s.used = set()

    def uname(s, n):
        base, k = n, 2
        while n in s.used: n = '%s_%d' % (base, k); k += 1
        s.used.add(n); return n
    def tname(s, t):
        return s.trees.get(t) or 'Tree%d' % t
    def oname(s, t, i):
        return s.objnames.get((t, i))
    def coord(s, v, cell):      # low byte characters, high byte signed pixels
        px = v >> 8
        return (v & 0xff) * cell + (px - 256 if px > 127 else px)
    def geom(s, o):
        return (s.coord(o['rx'], s.cw), s.coord(o['ry'], s.ch),
                s.coord(o['rw'], s.cw), s.coord(o['rh'], s.ch))

    # ---------- menus ----------
    def is_menu(s, objs):
        return any(o['type'] == 32 for o in objs)

    def accel(s, label):
        """'  New Game   ^N ' -> ('New Game', 'Ctrl<Key>n', '^N')"""
        m = ACCEL.search(label)
        if m:
            k, key = m.group(1), m.group(2)
            text = label[:m.start()].strip()
            if k.lower().startswith('alt'):
                return text, 'Meta<Key>%s' % key.lower(), 'Alt-%s' % key.upper()
            return text, 'Ctrl<Key>%s' % key.lower(), '^%s' % key.upper()
        m = FKEY.search(label)
        if m:
            k = m.group(1)
            ks = {'esc': 'Escape', 'del': 'Delete'}.get(k.lower(), k[0].upper() + k[1:].lower())
            if re.match(r'f\d', k, re.I): ks = k.upper()
            return label[:m.start()].strip(), '<Key>%s' % ks, k
        return label.strip(), None, None

    def menu(s, t, objs):
        name = s.tname(t)
        bar = s.r.children(objs, 0)
        active = s.r.children(objs, bar[0]['i'])[0]
        titles = s.r.children(objs, active['i'])
        drops = s.r.children(objs, bar[1]['i']) if len(bar) > 1 else []
        o, a = s.out, s.a
        s.header.append(('%s_SHELL' % name, name + 'Shell'))
        def menubar(n):
            for k, (ti, dr) in enumerate(zip(titles, drops)):
                tlabel = s.r.cstr(ti['spec']).strip()
                pname = s.uname((s.oname(t, ti['i']) or 'T%d' % ti['i']) + 'Pulldown')
                items = sorted(s.r.children(objs, dr['i']), key=lambda x: (x['ry'], x['rx']))
                if k == 0 and not a.keep_accessories:
                    # the desk menu: the program's own entries, then a
                    # separator, then six desk accessory slots
                    for j, it in enumerate(items):
                        if it['state'] & DISABLED and set(s.r.cstr(it['spec']).strip()) <= set('-'):
                            items = items[:j]; break
                def entries(m):
                    for it in items:
                        lab = s.r.cstr(it['spec']) if it['type'] in (26, 28, 32) else ''
                        if it['state'] & DISABLED and set(lab.strip()) <= set('-'):
                            o.widget(m, 'XmSeparator', s.uname('Sep%d' % it['i']), [])
                            continue
                        text, acc, acct = s.accel(lab)
                        iname = s.uname(s.oname(t, it['i']) or '%s%d' % (name, it['i']))
                        s.header.append(('%s_%s' % (name, iname), iname))
                        res = [('labelString', esc(text))]
                        if text and not a.no_mnemonics: res.append(('mnemonic', text[0]))
                        if acc: res += [('accelerator', acc), ('acceleratorText', esc(acct))]
                        if it['state'] & DISABLED: res.append(('sensitive', 'false'))
                        toggle = it['state'] & CHECKED or iname in a.toggle
                        if toggle:
                            res += [('set', 'true' if it['state'] & CHECKED else 'false'),
                                    ('visibleWhenOff', 'false'),
                                    ('valueChangedCallback', '%s(self);' % a.menu_function)]
                            o.widget(m, 'XmToggleButton', iname, res,
                                     av=(iname + 'AV', '@ = self:set;', 'self:set = @;'))
                        else:
                            res.append(('activateCallback', '%s(self);' % a.menu_function))
                            o.widget(m, 'XmPushButton', iname, res)
                o.widget(n, 'XmRowColumn', pname, [], flags=('mapped', 'menu_pulldown'), children=entries)
                cname = s.uname((s.oname(t, ti['i']) or 'T%d' % ti['i']) + 'Cascade')
                o.widget(n, 'XmCascadeButton', cname,
                         [('subMenuId', 'parent.' + pname), ('labelString', esc(tlabel))] +
                         ([] if a.no_mnemonics or not tlabel else [('mnemonic', tlabel[0])]))
        def main(n):
            o.widget(n, 'XmRowColumn', s.uname(name + 'Bar'), [], flags=('mapped', 'menu_bar'),
                     children=menubar)
            w, h = a.work
            o.widget(n, 'XmDrawingArea', s.uname(name + 'Work'),
                     [('width', w), ('height', h), ('resizePolicy', 'resize_none')])
        def shell(n):
            o.widget(n, 'XmMainWindow', s.uname(name + 'Main'), [], children=main)
        o.widget(0, 'ApplicationShell', name + 'Shell',
                 [('title', esc(a.title)), ('iconName', esc(a.title)), ('allowShellResize', 'true')],
                 av=(name + 'ShellAV', '@ = self;', None), children=shell)

    # ---------- dialogs ----------
    def font(s, o, ted=None):
        if ted and ted['font'] == 5: return a_small(s.a)
        return s.a.font

    def bitmap(s, name, w, h, data, wb):
        fn = '%s%s.xbm' % (s.a.bitmap_prefix, name.lower())
        rows = []
        for y in range(h):
            row = data[y * wb:(y + 1) * wb]
            # X bitmaps: least significant bit first
            rows += [int('{:08b}'.format(b)[::-1], 2) for b in row]
        txt = '#define %s_width %d\n#define %s_height %d\nstatic char %s_bits[] = {\n' % (
            name, wb * 8, name, h, name)
        txt += ',\n'.join('   ' + ', '.join('0x%02x' % b for b in rows[k:k + 12])
                          for k in range(0, len(rows), 12)) + '};\n'
        s.bitmaps[fn] = txt
        return os.path.join(s.a.bitmap_dir, fn) if s.a.bitmap_dir else fn

    def dialog(s, t, objs):
        name = s.tname(t)
        o, a = s.out, s.a
        root = objs[0]
        rx, ry, rw, rh = s.geom(root)
        s.header.append(('%s_SHELL' % name, name + 'Shell'))
        pad = a.pad

        def obj_widgets(n, parent, px, py):
            kids = s.r.children(objs, parent['i'])
            for c in kids:
                if c['flags'] & HIDETREE and not a.show_hidden: continue
                one(n, c, px, py)

        def one(n, c, px, py):
            x, y, w, h = s.geom(c)
            x += px; y += py
            ty, fl, st = c['type'], c['flags'], c['state']
            oname = s.oname(t, c['i'])
            wname = s.uname(oname or '%s%d' % (name, c['i']))
            if oname: s.header.append(('%s_%s' % (name, oname), wname))
            common = []
            if st & DISABLED: common.append(('sensitive', 'false'))
            kids = s.r.children(objs, c['i'])
            if ty in (20, 25, 27) or (kids and ty not in (26,)):
                # a box: a frame for its children
                thick = (c['spec'] >> 16) & 0xff
                thick = thick - 256 if thick > 127 else thick
                if ty == 25 and not kids: return
                radio = any(k['flags'] & RBUTTON for k in kids)
                res = [('x', x), ('y', y), ('width', max(w, 1)), ('height', max(h, 1)),
                       ('marginWidth', 0), ('marginHeight', 0),
                       ('borderWidth', abs(thick) if ty in (20, 27) else 0)] + common
                if ty == 27:        # BOXCHAR: a character in a box
                    ch = chr((c['spec'] >> 24) & 0xff)
                    ch = ATARI.get(ord(ch), ch)
                    o.widget(n, 'XmLabel', wname, res[:4] + [('labelString', esc(ch)), ('fontList', a.font),
                             ('borderWidth', abs(thick)), ('recomputeSize', 'false')] + common)
                    return
                if radio:
                    o.widget(n, 'XmRowColumn', wname, res + [('packing', 'pack_none'),
                             ('radioBehavior', 'true'), ('isHomogeneous', 'false'),
                             ('resizeWidth', 'false'), ('resizeHeight', 'false')],
                             children=lambda m: obj_widgets(m, c, 0, 0))
                elif kids:
                    o.widget(n, 'XmBulletinBoard', wname, res + [('resizePolicy', 'resize_none')],
                             children=lambda m: obj_widgets(m, c, 0, 0))
                elif ty == 20 and thick:
                    o.widget(n, 'XmBulletinBoard', wname, res + [('resizePolicy', 'resize_none')])
                return
            if ty == 26:            # BUTTON
                text = s.r.cstr(c['spec']).strip()
                geo = [('x', x - pad), ('y', y - pad), ('width', w + 2 * pad), ('height', h + 2 * pad),
                       ('recomputeSize', 'false'), ('marginWidth', 0), ('marginHeight', 0),
                       ('highlightThickness', 0), ('shadowThickness', 2),
                       ('labelString', esc(text)), ('fontList', a.font)]
                if fl & (EXIT | TOUCHEXIT):
                    cb = '%s(self, %d); Hide(toplevel); Return(self, "%d");' % (a.exit_function, c['i'], c['i'])
                    # Motif's default-button frame needs more room than a GEM
                    # button has: GEM's thicker outline is a border instead
                    o.widget(n, 'XmPushButton', wname, geo + [('showAsDefault', 0),
                             ('defaultButtonShadowThickness', 0),
                             ('borderWidth', 1 if fl & DEFAULT else 0),
                             ('activateCallback', cb)] + common)
                elif fl & (SELECTABLE | RBUTTON):
                    o.widget(n, 'XmToggleButton', wname, geo + [
                             ('indicatorOn', 'false'),
                             ('set', 'true' if st & SELECTED else 'false')] + common,
                             av=(wname + 'AV', '@ = self:set;', 'self:set = @;'))
                else:
                    o.widget(n, 'XmLabel', wname, geo + [('borderWidth', 1)] + common)
                return
            if ty in (21, 22, 29, 30):  # TEXT BOXTEXT FTEXT FBOXTEXT
                td = s.r.ted(c)
                f = a.small if td['font'] == 5 else a.font
                fcw = a.small_cell[0] if td['font'] == 5 else s.cw
                just = ['alignment_beginning', 'alignment_end', 'alignment_center'][td['just'] % 3]
                if ty in (29, 30) and fl & EDITABLE:
                    tm = td['tmpl']
                    pre = tm.split('_')[0]
                    post = tm[tm.rfind('_') + 1:] if '_' in tm else ''
                    nchar = tm.count('_')
                    tw = len(tm) * fcw
                    tx = x + {0: 0, 1: w - tw, 2: (w - tw) // 2}[td['just'] % 3]
                    if pre.strip():
                        o.widget(n, 'XmLabel', s.uname(wname + 'Label'),
                                 [('x', tx), ('y', y), ('labelString', esc(pre)), ('fontList', f),
                                  ('marginWidth', 0), ('marginHeight', 0)] + common)
                    fx = tx + len(pre) * fcw
                    text = td['text'] if not td['text'].startswith('@') else ''
                    o.widget(n, 'XmTextField', wname,
                             [('x', fx - pad), ('y', y - pad - 2), ('columns', nchar), ('maxLength', nchar),
                              ('fontList', f), ('marginWidth', 2), ('marginHeight', 1),
                              ('value', esc(text))] + common,
                             av=(wname + 'AV', '@ = self:value;', 'self:value = @;'))
                    if post.strip():
                        o.widget(n, 'XmLabel', s.uname(wname + 'Post'),
                                 [('x', fx + nchar * fcw + pad), ('y', y), ('labelString', esc(post)),
                                  ('fontList', f), ('marginWidth', 0), ('marginHeight', 0)] + common)
                    return
                text = td['text']
                if ty in (29, 30):      # an FTEXT that is not editable: template filled in
                    it = iter(text); text = ''.join(next(it, ' ') if ch == '_' else ch for ch in td['tmpl'])
                res = [('x', x), ('y', y), ('width', max(w, 1)), ('height', max(h, 1)),
                       ('labelString', esc(text)), ('fontList', f), ('alignment', just),
                       ('marginWidth', 0), ('marginHeight', 0), ('recomputeSize', 'false')]
                if ty in (22, 30) and td['thick']:
                    res.append(('borderWidth', abs(td['thick'])))
                o.widget(n, 'XmLabel', wname, res + common,
                         av=(wname + 'AV', '@ = self:labelString;', 'self:labelString = @;'))
                return
            if ty in (28, 32):      # STRING, TITLE
                text = s.r.cstr(c['spec'])
                if st & DISABLED and set(text.strip()) <= set('-'):
                    o.widget(n, 'XmSeparator', wname, [('x', x), ('y', y), ('width', w), ('height', h)])
                    return
                lead = len(text) - len(text.lstrip(' '))
                if fl & (EXIT | TOUCHEXIT):
                    o.widget(n, 'XmPushButton', wname,
                             [('x', x + lead * s.cw), ('y', y), ('labelString', esc(text.strip())),
                              ('fontList', a.font), ('shadowThickness', 0), ('marginWidth', 0), ('marginHeight', 0),
                              ('activateCallback', '%s(self, %d); Hide(toplevel); Return(self, "%d");' % (a.exit_function, c['i'], c['i']))] + common)
                    return
                o.widget(n, 'XmLabel', wname,
                         [('x', x + lead * s.cw), ('y', y), ('labelString', esc(text.strip())),
                          ('fontList', a.font), ('marginWidth', 0), ('marginHeight', 0)] + common,
                         av=(wname + 'AV', '@ = self:labelString;', 'self:labelString = @;'))
                return
            if ty == 23:            # IMAGE
                bw, bh, data, wb = s.r.bitblk(c['spec'])
                f = s.bitmap(wname, bw, bh, data, wb)
                o.widget(n, 'XmLabel', wname, [('x', x), ('y', y), ('labelType', 'pixmap'),
                         ('labelPixmap', f), ('marginWidth', 0), ('marginHeight', 0)] + common)
                return
            if ty in (31, 33):      # ICON, CICON (its monochrome icon)
                if ty == 33 and not s.r.vrsn & 4: return
                if ty == 31:
                    ib = s.r.iconblk(c['spec'])
                else:
                    ci = s.cicon_off(c['spec'])
                    if ci is None: return
                    ib = s.r.iconblk(ci[1])
                    wb, hh = ib['wb'], ib['h']
                    ib['data'] = s.r.d[ci[1] + 38:ci[1] + 38 + wb * hh]   # mono data, then mask, follow the block
                    ib['mask'] = s.r.d[ci[1] + 38 + wb * hh:ci[1] + 38 + 2 * wb * hh]
                    ib['text'] = s.r.d[ci[1] + 38 + 2 * wb * hh:ci[1] + 50 + 2 * wb * hh].split(b'\0')[0].decode('latin1')
                f = s.bitmap(wname, ib['w'], ib['h'], ib['data'], ib['wb'])
                o.widget(n, 'XmLabel', wname, [('x', x + ib['xi']), ('y', y + ib['yi']), ('labelType', 'pixmap'),
                         ('labelPixmap', f), ('marginWidth', 0), ('marginHeight', 0)] + common)
                if ib['text'].strip():
                    o.widget(n, 'XmLabel', s.uname(wname + 'Text'),
                             [('x', x + ib['xt']), ('y', y + ib['yt']), ('width', max(ib['wt'], 1)),
                              ('height', max(ib['ht'], 1)), ('labelString', esc(ib['text'])),
                              ('fontList', a.small), ('recomputeSize', 'false'),
                              ('marginWidth', 0), ('marginHeight', 0)] + common)
                return
            # USERDEF and anything else: an empty, named drawing area of its size
            o.widget(n, 'XmDrawingArea', wname, [('x', x), ('y', y), ('width', max(w, 1)),
                     ('height', max(h, 1)), ('resizePolicy', 'resize_none')] + common)

        def board(n):
            o.widget(n, 'XmBulletinBoard', s.uname(name + 'Board'),
                     [('width', rw + 2 * a.margin), ('height', rh + 2 * a.margin), ('marginWidth', 0),
                      ('marginHeight', 0), ('resizePolicy', 'resize_none'), ('noResize', 'true')],
                     children=lambda m: obj_widgets(m, root, a.margin, a.margin))
        o.widget(0, 'TopLevelShell', name + 'Shell',
                 [('title', esc(a.title)), ('iconName', esc(a.title)), ('allowShellResize', 'false')],
                 flags=('popup',), av=(name + 'ShellAV', '@ = self;', None), children=board)

    def cicon_off(s, idx):
        """the CICONBLK of a colour icon: its monochrome ICONBLK comes first"""
        try:
            ext = struct.unpack('>H', s.r.d[34:36])[0]          # rsh_rssize: the extension array
            table = s.r.long(ext + 4)                           # cicon_offset
            n = 0
            while s.r.long(table + 4 * n) != 0xffffffff: n += 1
            off = table + 4 * (n + 1)                           # the CICONBLKs follow the -1L
            for k in range(idx):                                # each: ICONBLK, LONG count, data, text, cicons
                ib = s.r.iconblk(off); wb = ib['wb']
                ncol = s.r.long(off + 34)
                off += 38 + 2 * wb * ib['h'] + 12
                for _ in range(ncol):
                    planes = s.r.word(off); sel = s.r.long(off + 10)
                    size = wb * ib['h']
                    off += 22 + size * planes + size + ((size * planes + size) if sel else 0)
            return ('cicon', off)
        except Exception:
            return None

    # ---------- alerts ----------
    def alerts(s):
        for k, text in enumerate(s.r.free_strings()):
            name = s.strnames.get(k) or 'String%d' % k
            m = re.match(r'\[(\d)\]\[(.*?)\]\[(.*?)\]', text, re.S)
            s.header.append(('%s_STR' % name, text))
            if not m: continue
            icon, msg, buttons = int(m.group(1)), m.group(2).split('|'), m.group(3).split('|')
            shell = name + 'Shell'
            s.header.append(('%s_SHELL' % name, shell))
            kind = {1: 'dialog_warning', 2: 'dialog_question', 3: 'dialog_error'}.get(icon, 'dialog_message')
            res = [('dialogType', kind), ('messageString', esc('\n'.join(x.strip() for x in msg))),
                   ('noResize', 'true')]
            cbs = ['okLabelString', 'cancelLabelString', 'helpLabelString']
            cbn = ['okCallback', 'cancelCallback', 'helpCallback']
            for b, lab in enumerate(buttons[:3]):
                res += [(cbs[b], esc(lab.strip())), (cbn[b], '%s(self, %d); Hide(toplevel); Return(self, "%d");' % (a.exit_function, b + 1, b + 1))]
            o = s.out
            def box(n, res=res, buttons=buttons, name=name):
                o.widget(n, 'XmMessageBox', s.uname(name + 'Box'), res)
            o.widget(0, 'TopLevelShell', shell, [('title', esc(s.a.title)), ('allowShellResize', 'true')],
                     flags=('popup',), av=(shell + 'AV', '@ = self;', None), children=box)
            if len(buttons) < 3:
                # hide the message box's unused buttons from the program side:
                # FaceMaker has no resource for that, so the header says which
                s.header.append(('%s_BUTTONS' % name, len(buttons)))

    def run(s):
        for t in range(s.r.ntree):
            objs = s.r.objects(t)
            (s.menu if s.is_menu(objs) else s.dialog)(t, objs)
        s.alerts()
        return '\n'.join(s.out.lines) + '\n'


def a_small(a): return a.small


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('rsc'); ap.add_argument('names', nargs='?')
    ap.add_argument('-o', '--output', help='the .fm file (default: standard output)')
    ap.add_argument('-t', '--title', help='window titles (default: the file name)')
    ap.add_argument('--cell', default='8x16', help='GEM character cell, WxH: 8x16 for ST high and TT '
                    'resolutions, 8x8 for ST low and medium (default 8x16)')
    ap.add_argument('--font', default='8x16', help='X font for the GEM system font (default 8x16)')
    ap.add_argument('--small', default='6x10', help='X font for the small GEM font (default 6x10)')
    ap.add_argument('--small-cell', default='6x10')
    ap.add_argument('--pad', type=int, default=4, help='pixels added round buttons and fields for '
                    'Motif\'s shadows (default 4)')
    ap.add_argument('--margin', type=int, default=8, help='pixels round a dialog (default 8)')
    ap.add_argument('--work', default='640x400', help='size of the menu tree\'s work area (default 640x400)')
    ap.add_argument('--exit-function', default='RscExit', help='Face function exit buttons call with '
                    'their widget and object index (FmAttachFunction(name, fn, "None", 2, "Widget", "Int"); '
                    'default RscExit)')
    ap.add_argument('--menu-function', default='RscMenu', help='Face function every menu item calls '
                    'with its widget; the program attaches it with FmAttachFunction (default RscMenu)')
    ap.add_argument('--toggle', default='', help='comma-separated menu items to make toggles '
                    '(items CHECKED in the RSC always are)')
    ap.add_argument('--keep-accessories', action='store_true', help='keep the desk menu\'s accessory slots')
    ap.add_argument('--no-mnemonics', action='store_true')
    ap.add_argument('--show-hidden', action='store_true', help='also map HIDETREE objects')
    ap.add_argument('--header', help='write a C header with the shell, widget and string names')
    ap.add_argument('--bitmap-dir', default='', help='where the .xbm files will be on ASV '
                    '(default: next to the program); the files are written next to the output')
    ap.add_argument('--bitmap-prefix', default='', help='prefix for the .xbm file names')
    a = ap.parse_args()
    cell = lambda v: tuple(int(x) for x in v.lower().split('x'))
    a.cell, a.small_cell, a.work = cell(a.cell), cell(a.small_cell), cell(a.work)
    a.toggle = set(x for x in a.toggle.split(',') if x)
    if not a.title: a.title = os.path.splitext(os.path.basename(a.rsc))[0].capitalize()
    r = Rsc(open(a.rsc, 'rb').read())
    names = read_names(a.names, r)
    c = Conv(r, names, a)
    fm = c.run()
    if a.output:
        open(a.output, 'w', encoding='latin1', errors='replace').write(fm)
        outdir = os.path.dirname(os.path.abspath(a.output))
    else:
        sys.stdout.buffer.write(fm.encode('latin1', 'replace'))
        outdir = '.'
    for fn, txt in c.bitmaps.items():
        open(os.path.join(outdir, fn), 'w').write(txt)
    if a.header:
        g = re.sub(r'\W', '_', os.path.basename(a.header).upper())
        h = ['/* made by rsc2fm from %s */' % os.path.basename(a.rsc), '#ifndef %s' % g, '#define %s' % g]
        seen = set()
        for k, v in c.header:
            k = re.sub(r'\W', '_', k).upper()
            if k in seen: continue
            seen.add(k)
            if isinstance(v, int): h.append('#define %s %d' % (k, v))
            else: h.append('#define %s "%s"' % (k, v.replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n')))
        h.append('#endif')
        open(a.header, 'w', encoding='latin1', errors='replace').write('\n'.join(h) + '\n')


if __name__ == '__main__':
    main()
