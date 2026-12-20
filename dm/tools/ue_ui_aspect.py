#!/usr/bin/env python3
"""UI at another shape for an Unreal Engine 4.19 game whose UMG screens are laid out on a fixed 16:9 design frame: a RomFS overlay with a patch pak of the game's own
widget packages, re-anchored so that a taller window lays the UI out as a native layout would (DRAGON BALL FighterZ, game.tsv ue_ui_layout).

Why: Arc System Works builds each screen on a 3840x2160 canvas set in the middle of the window ("All", "AnimOff", ...: a CanvasPanel slot anchored at the centre with
that fixed size). The window is the picture's shape (dbfz_aspect.c sets r.SetRes), so at 4:3 every screen sat in a 16:9 band across the middle: corner pieces 180 rows
from the edges, dims and fades ending at the band, a dialogue box floating above the bottom. Inside that frame the designers' anchors are real (the Zeni counter at the
top right, the help bar at the bottom), so the layout itself says where a piece belongs. Moving drawn pixels after the fact (the host's old vertex hook) had to guess it
per frame and split lists, flickered and missed screens.

What it does (one pass over the UI packages; 16:9 itself is unchanged, every edit keeps a piece's 16:9 box):
 - a canvas that is the whole design frame (the screen's frame boxes) is stretched over the window's height: its pieces then lay out against the window's top and bottom;
 - every piece in such a frame is anchored to the edge it belongs to: one it touches at 16:9 (within a tenth of the height), else the near quarter when it stays in that
   half, else the middle (zone()). Pieces that belong together share one decision: lines and lists (same edges, small gaps), grids and clusters (touching pieces of a
   size), and pieces lying on a panel (a window's title on its frame). A frame-sized box set off from the frame (the start of a slide, the title's bars around PRESS ANY
   BUTTON) moves as one piece by where its content is;
 - a widget whose script places pieces by their slot positions keeps those pieces (and what they hold) as they are (codewho()); a profile's ue_ui_rigid screens move only
   whole frames, rigidly, and a ue_ui_link frame moves with its leader (the character select: its cursors are put on the roster's icons from their positions);
 - an auto-sized widget centred in a screen whose own layout is a screen (the shop's capsule layout) is stretched over the window;
 - 16:9 pictures (a frame-sized Image with a texture) keep their size: the host scales them to cover the window (dbfz_aspect.c);
 - margin-track animations of a re-anchored slot (LayoutData.Offsets) get their keys mapped the same way, in the section and in the animation's precompiled evaluation
   template, which keeps its own copy of each curve (same key count, replaced in place);
 - only the vertical axis changes: a wider window keeps the game's own horizontal layout (menus in the middle 16:9, as Banana Native's other wide games).
Both the class's own widget tree and its WidgetArchetype's (the template the game instances at run time) are edited.

Packages: cooked, unversioned (file version 0), tagged properties; legacy version 4 paks (zlib blocks). The overlay is <out>/<pak folder>/<name>_P.pak: Unreal mounts every
pak of the folder and a _P pak wins. Made from the player's own files at Prepare (scripts/pack_android.py), never shipped.

Usage:
  ue_ui_aspect.py <romfs> <out> [--game ID]           the overlay into <out>/ (<out>/ue_ui_aspect.tsv last)
  ue_ui_aspect.py <romfs> --plan <asset> [--game ID]  what the rules decide for one widget package (RomFS path without .uasset, under the profile's UI folder)
<romfs> is a RomFS folder, a RomFS image or a .nup's <file>.nup:update/<version>/romfs (dm/tools/romfs.py). Exit 1 on error."""
import argparse, collections, hashlib, os, struct, sys, zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE)); sys.path.insert(0, str(HERE.parent / 'games'))
import romfs   # noqa: E402

MANIFEST = 'ue_ui_aspect.tsv'
FW, FH = 3840.0, 2160.0   # the design frame
P0 = (0.0, 0.0, FW, FH)
TAG = 0x9E2A83C1
PAK_MAGIC = 0x5A6F12E1
BLOCK = 0x10000   # compression block of the written pak


class Error(Exception): pass


# ---- Legacy pak (version 4) ----

def _fstr(b, o):
    n = struct.unpack_from('<i', b, o)[0]; o += 4
    if n < 0: return b[o:o - 2 * n].decode('utf-16-le').rstrip('\0'), o - 2 * n
    return b[o:o + n].decode('latin1').rstrip('\0'), o + n


class Pak:
    """A pak's index and its files (stored or zlib)"""
    def __init__(self, path):
        self.f = romfs.open(path, 'rb')
        self.f.seek(0, 2); size = self.f.tell(); self.f.seek(size - 44)
        magic, ver, io, isz = struct.unpack('<IiQQ', self.f.read(24))
        if magic != PAK_MAGIC: raise Error(f'{path}: not a pak (magic {magic:#x})')
        if ver != 4: raise Error(f'{path}: pak version {ver}; this tool reads version 4 (Unreal Engine 4.19)')
        self.f.seek(io); b = self.f.read(isz)
        self.mount, o = _fstr(b, 0); n = struct.unpack_from('<i', b, o)[0]; o += 4
        self.e = {}
        for _ in range(n):
            name, o = _fstr(b, o)
            off, sz, usz, cm = struct.unpack_from('<QQQi', b, o); o += 48
            blocks = []
            if cm:
                nb = struct.unpack_from('<i', b, o)[0]; o += 4
                blocks = [struct.unpack_from('<QQ', b, o + 16 * k) for k in range(nb)]; o += 16 * nb
            enc = b[o]; o += 5
            self.e[name] = (off, sz, usz, cm, blocks, enc)

    def read(self, name):
        off, sz, usz, cm, blocks, enc = self.e[name]
        if enc: raise Error(f'{name}: encrypted in the pak')
        if not cm:
            self.f.seek(off + 53); return self.f.read(usz)
        if cm != 1: raise Error(f'{name}: compression method {cm} (zlib is 1)')
        out = bytearray()
        for a, z in blocks:
            self.f.seek(a); out += zlib.decompress(self.f.read(z - a))
        return bytes(out)


def write_pak(entries, path, mount='../../../'):
    """A version 4 pak of [(name, bytes)], zlib in 64 KiB blocks (block offsets absolute, as version 4 has them)"""
    def fstr(s): e = s.encode('latin1') + b'\0'; return struct.pack('<i', len(e)) + e
    idx = bytearray(fstr(mount) + struct.pack('<i', len(entries)))
    with open(path, 'wb') as f:
        for name, data in entries:
            chunks = [zlib.compress(data[i:i + BLOCK], 6) for i in range(0, len(data), BLOCK)] or [zlib.compress(b'', 6)]
            off = f.tell(); hsize = 8 + 8 + 8 + 4 + 20 + 4 + 16 * len(chunks) + 1 + 4
            blocks, pos = [], off + hsize
            for c in chunks: blocks.append((pos, pos + len(c))); pos += len(c)
            body = b''.join(chunks); h = hashlib.sha1(body).digest()
            rec = lambda o: (struct.pack('<qqqi', o, len(body), len(data), 1) + h + struct.pack('<i', len(blocks))
                             + b''.join(struct.pack('<qq', a, z) for a, z in blocks) + b'\0' + struct.pack('<I', BLOCK))
            f.write(rec(0) + body)
            idx += fstr(name) + rec(off)
        io = f.tell(); f.write(idx)
        f.write(b'\0' + struct.pack('<Iiqq', PAK_MAGIC, 4, io, len(idx)) + hashlib.sha1(bytes(idx)).digest())


# ---- Cooked packages ----

class Prop:
    __slots__ = ('name', 'type', 'sub', 'idx', 'tag', 'val', 'kids')


class Pkg:
    """One package (.uasset + .uexp): names, imports, exports, tagged properties; edits rebuild it (names added, exports resized)"""
    def __init__(self, ua, ue):
        self.ua = bytearray(ua); b = self.ua
        g = lambda o: struct.unpack_from('<i', b, o)[0]
        if struct.unpack_from('<I', b, 0)[0] != TAG or g(4) != -7 or g(12) != 0 or g(20) != 0:
            raise Error('not a cooked unversioned package of Unreal Engine 4.19')
        self.hdr = g(24)
        if self.hdr != len(ua): raise Error(f'header size {self.hdr}, the .uasset is {len(ua)} bytes')
        self.ncount, self.noff, self.ecount, self.eoff, self.icount, self.ioff = g(41), g(45), g(57), g(61), g(65), g(69)
        o = self.noff; self.names = []
        for _ in range(self.ncount):
            nm, o = _fstr(b, o); self.names.append(nm); o += 4
        self.nend = o
        self.nidx = {n: i for i, n in enumerate(self.names)}
        self.imports = []; o = self.ioff
        for _ in range(self.icount):
            cp, cpn, cn, cnn, outer, on, onn = struct.unpack_from('<iiiiiii', b, o); o += 28
            self.imports.append((self.names[cn], self.names[on], outer))
        self.exports = []; o = self.eoff
        for _ in range(self.ecount):
            ci, si, ti, oi, ni, nn, fl = struct.unpack_from('<iiiiiiI', b, o); sz, off = struct.unpack_from('<qq', b, o + 28)
            self.exports.append(dict(pos=o, cls=ci, outer=oi, name=self.names[ni] + (f'_{nn - 1}' if nn else ''), size=sz, off=off)); o += 104
        self.data = [bytes(ue[e['off'] - self.hdr:e['off'] - self.hdr + e['size']]) for e in self.exports]
        self.order = sorted(range(len(self.exports)), key=lambda i: self.exports[i]['off'])
        pos = self.hdr
        for i in self.order:
            if self.exports[i]['off'] != pos: raise Error('exports not contiguous')
            pos += self.exports[i]['size']
        self.tail = bytes(ue[pos - self.hdr:]); self.newnames = []

    def name(self, n):
        if n not in self.nidx: self.nidx[n] = len(self.names); self.names.append(n); self.newnames.append(n)
        return self.nidx[n]

    def fname(self, b, o):
        i, n = struct.unpack_from('<ii', b, o); return self.names[i] + (f'_{n - 1}' if n else '')

    def objname(self, i):
        if i > 0: return self.exports[i - 1]['name']
        if i < 0: return self.imports[-i - 1][1]

    def clsname(self, e): return self.objname(e['cls'])

    def parse(self, b, o, end):
        out = []
        while o < end:
            p = Prop(); st = o; p.name = self.fname(b, o)
            if p.name == 'None': return out, o + 8
            p.type = self.fname(b, o + 8); size, p.idx = struct.unpack_from('<ii', b, o + 16); o += 24; p.sub = None
            if p.type == 'StructProperty': p.sub = self.fname(b, o); o += 24
            elif p.type == 'BoolProperty': o += 1
            elif p.type in ('ByteProperty', 'EnumProperty', 'ArrayProperty', 'SetProperty'): p.sub = self.fname(b, o); o += 8
            elif p.type == 'MapProperty': p.sub = self.fname(b, o); o += 16
            o += 17 if b[o] else 1
            p.tag = bytes(b[st:o]); p.val = bytes(b[o:o + size]); p.kids = None
            out.append(p); o += size
        raise Error('a property list without its None')

    def ser(self, props):
        out = bytearray()
        for p in props:
            v = self.ser(p.kids) if p.kids is not None else p.val
            t = bytearray(p.tag); struct.pack_into('<i', t, 16, len(v)); out += t + v
        return bytes(out + struct.pack('<ii', self.name('None'), 0))

    def descend(self, p):
        if p.kids is None and p.type == 'StructProperty': p.kids, _ = self.parse(p.val, 0, len(p.val))
        return p.kids

    def mk(self, name, typ, val, sub=None):
        p = Prop(); p.name, p.type, p.sub, p.idx, p.val, p.kids = name, typ, sub, 0, val, None
        t = struct.pack('<iiiiii', self.name(name), 0, self.name(typ), 0, len(val), 0)
        if typ == 'StructProperty': t += struct.pack('<ii', self.name(sub), 0) + b'\0' * 16
        p.tag = t + b'\0'; return p

    def props(self, i):
        b = self.data[i]; props, end = self.parse(b, 0, len(b)); return props, b[end:]

    def set_props(self, i, props, trail): self.data[i] = self.ser(props) + trail

    def build(self):
        b = bytearray(self.ua); nb = bytearray()
        for n in self.newnames:
            e = n.encode('latin1') + b'\0'; nb += struct.pack('<i', len(e)) + e + b'\0\0\0\0'
        dn = len(nb); b[self.nend:self.nend] = nb
        for o in (53, 61, 69, 73, 81, 85, 89, 165, 189):   # the summary's offsets past the name table
            v = struct.unpack_from('<i', b, o)[0]
            if v: struct.pack_into('<i', b, o, v + dn)
        struct.pack_into('<i', b, 41, len(self.names)); struct.pack_into('<i', b, 24, self.hdr + dn)
        for k in range(struct.unpack_from('<i', b, 109)[0]): struct.pack_into('<i', b, 113 + 8 * k + 4, len(self.names))
        pos = self.hdr + dn; ue = bytearray()
        for i in self.order:
            struct.pack_into('<qq', b, self.exports[i]['pos'] + dn + 28, len(self.data[i]), pos); pos += len(self.data[i]); ue += self.data[i]
        ue += self.tail
        struct.pack_into('<q', b, 169, self.hdr + dn + len(ue) - 4)   # BulkDataStartOffset: the end, before the .uexp's closing tag
        return bytes(b), bytes(ue)


def sprops(props): return {p.name: p for p in props}
def f32(p): return struct.unpack('<f', p.val)[0]
def i32(p): return struct.unpack('<i', p.val)[0]
def v2(p): return struct.unpack('<2f', p.val)


def struct_array(k, p):
    """an ArrayProperty of tagged structs → [property lists]"""
    b = p.val; n = struct.unpack_from('<i', b, 0)[0]; o = 4 + 49
    out = []
    for _ in range(n):
        props, o = k.parse(b, o, len(b)); out.append(props)
    return out


def obj_array(p): n = struct.unpack_from('<i', p.val, 0)[0]; return list(struct.unpack_from(f'<{n}i', p.val, 4))


KEYF = '<BBBffffff'   # FRichCurveKey: interp, tangent, weight modes, time, value, arrive tangent and weight, leave tangent and weight


def curve_keys(k, cp):
    m = sprops(k.descend(cp))
    if 'Keys' not in m: return []
    b = m['Keys'].val; n = struct.unpack_from('<i', b, 0)[0]
    return [list(struct.unpack_from(KEYF, b, 53 + 27 * j)) for j in range(n)]


# ---- Widget trees ----

class Slot: pass


def read_slot(k, i):
    props, _ = k.props(i); m = sprops(props); s = Slot(); s.i = i; s.cls = k.clsname(k.exports[i])
    s.parent = i32(m['Parent']) if 'Parent' in m else None
    s.content = i32(m['Content']) if 'Content' in m else None
    s.auto, s.mn, s.mx, s.off, s.al = False, (0.0, 0.0), (0.0, 0.0), [0.0] * 4, (0.0, 0.0)
    s.ha = s.va = None; s.pad = None
    if s.cls == 'CanvasPanelSlot':
        if 'bAutoSize' in m: s.auto = bool(m['bAutoSize'].tag[24])
        if 'LayoutData' in m:
            lm = sprops(k.descend(m['LayoutData']))
            if 'Anchors' in lm:
                am = sprops(k.descend(lm['Anchors']))
                if 'Minimum' in am: s.mn = v2(am['Minimum'])
                if 'Maximum' in am: s.mx = v2(am['Maximum'])
            if 'Offsets' in lm:
                om = sprops(k.descend(lm['Offsets']))
                for j, n in enumerate(('Left', 'Top', 'Right', 'Bottom')):
                    if n in om: s.off[j] = f32(om[n])
            if 'Alignment' in lm: s.al = v2(lm['Alignment'])
    else:
        if 'HorizontalAlignment' in m: s.ha = k.fname(m['HorizontalAlignment'].val, 0)
        if 'VerticalAlignment' in m: s.va = k.fname(m['VerticalAlignment'].val, 0)
        s.pad = m.get('Padding')
    return s


def box(s, P):
    """a canvas slot's box in its parent's box P at 16:9; None when its size is its content's"""
    if s.cls != 'CanvasPanelSlot' or s.auto: return None
    x0, y0, x1, y1 = P; W, H = x1 - x0, y1 - y0; L, T, R, B = s.off
    if s.mn[0] == s.mx[0]: bx0 = x0 + s.mn[0] * W + L - s.al[0] * R; bx1 = bx0 + R
    else: bx0 = x0 + s.mn[0] * W + L; bx1 = x0 + s.mx[0] * W - R
    if s.mn[1] == s.mx[1]: by0 = y0 + s.mn[1] * H + T - s.al[1] * B; by1 = by0 + B
    else: by0 = y0 + s.mn[1] * H + T; by1 = y0 + s.mx[1] * H - B
    return (bx0, by0, bx1, by1)


def near(a, b, t=2.0): return abs(a - b) <= t
def isfull(b): return b is not None and all(near(u, v) for u, v in zip(b, P0))


def zone(a0, a1, size):
    """the edge a piece belongs to (0 top, 1 bottom, 0.5 the middle): one it touches at 16:9 (within a tenth), else the near quarter when it stays in that half"""
    if a0 <= 0.1 * size and a1 < 0.9 * size: return 0.0
    if a1 >= 0.9 * size and a0 > 0.1 * size: return 1.0
    if a0 <= 0.25 * size and a1 <= 0.5 * size: return 0.0
    if a1 >= 0.75 * size and a0 >= 0.5 * size: return 1.0
    return 0.5


def centred_auto(s):
    return s.cls == 'CanvasPanelSlot' and s.auto and tuple(s.mn) == (0.5, 0.5) and tuple(s.mx) == (0.5, 0.5) and tuple(s.al) == (0.5, 0.5) and abs(s.off[0]) < 1 and abs(s.off[1]) < 1


class Asset:
    """a widget package's slots and trees"""
    def __init__(self, pak, path):
        self.path = path
        self.k = k = Pkg(pak.read(path + '.uasset'), pak.read(path + '.uexp'))
        self.slots, self.kids, self.trees = {}, collections.defaultdict(list), []
        for i, e in enumerate(k.exports):
            c = k.clsname(e)
            if c and c.endswith('Slot'):
                s = read_slot(k, i); self.slots[s.content] = s; self.kids[s.parent].append(s)
        for i, e in enumerate(k.exports):
            if k.clsname(e) == 'WidgetTree':
                m = sprops(k.props(i)[0])
                if 'RootWidget' in m: self.trees.append((i32(m['RootWidget']), e['outer']))
        self.gen = {e['name']: i + 1 for i, e in enumerate(k.exports) if k.clsname(e) == 'WidgetBlueprintGeneratedClass'}
        self.funcs = {on for cn, on, o in k.imports if cn == 'Function'}

    def wcls(self, w): return self.k.clsname(self.k.exports[w - 1]) if w and w > 0 else None
    def wname(self, w): return self.k.exports[w - 1]['name'] if w and w > 0 else '?'

    def image_art(self, w):
        """an Image showing a texture (a picture, not a flat colour or a material effect)"""
        k = self.k
        if self.wcls(w) != 'Image': return False
        m = sprops(k.props(w - 1)[0])
        if 'Brush' not in m: return False
        bm = sprops(k.descend(m['Brush']))
        if 'ResourceObject' not in bm: return False
        r = i32(bm['ResourceObject'])
        if r < 0: return k.imports[-r - 1][0] in ('Texture2D', 'TextureRenderTarget2D')
        return r > 0 and k.clsname(k.exports[r - 1]) == 'Texture2D'

    def main_trees(self):
        """[(root widget, class name, class export)]: the class's own tree and its WidgetArchetype's"""
        out = []
        for root, outer in self.trees:
            if outer <= 0: continue
            oe = self.k.exports[outer - 1]; oc = self.k.clsname(oe)
            if oc == 'WidgetBlueprintGeneratedClass': out.append((root, oe['name'], outer))
            elif oe['name'].startswith('WidgetArchetype') and oc in self.gen: out.append((root, oc, self.gen[oc]))
        return out

    def centre_designed(self, root):
        """a widget laid out from the centre of a whole design frame (the mode title: its bar anchored at the centre, 1920 left and 1080 up, at the frame's top
        left corner), whatever size its own slot has: it is given the whole screen wherever it is set, and its pieces follow the rules"""
        for s in self.kids.get(root, []):
            b = box(s, P0)
            if s.cls != 'CanvasPanelSlot' or s.auto or b is None or tuple(s.mn) != (0.5, 0.5) or tuple(s.mx) != (0.5, 0.5): continue
            if b[2] - b[0] < 0.5 * FW or b[2] - b[0] > 0.9 * FW or b[3] - b[1] > 0.5 * FH: continue
            if (near(b[0], 0) or near(b[2], FW)) and (near(b[1], 0) or near(b[3], FH)): return True
        return False

    def screen_root(self, root):
        """a root canvas laid out on the whole design frame (a screen, not a list item): it holds a frame-sized box, or its pieces reach across most of it both ways"""
        bs = [b for b in (box(s, P0) for s in self.kids.get(root, [])) if b]
        if any(near(b[2] - b[0], FW) and near(b[3] - b[1], FH) for b in bs): return True
        if not bs: return False
        return max(b[2] for b in bs) - min(b[0] for b in bs) >= 0.8 * FW and max(b[3] for b in bs) - min(b[1] for b in bs) >= 0.8 * FH


POS_CALLS = {'SetPosition', 'GetPosition', 'SetOffsets', 'GetOffsets', 'SetLayout', 'GetLayout', 'SetAnchors', 'SetAlignment', 'SetSize', 'GetSize'}


def codewho(a):
    """the widget variables a script reads or places by slot position: those its functions that call a position call refer to"""
    k = a.k
    imp = {-(i + 1) for i, (cn, on, o) in enumerate(k.imports) if cn == 'Function' and on in POS_CALLS}
    props = {i + 1: e['name'] for i, e in enumerate(k.exports) if k.clsname(e) == 'ObjectProperty'}
    who = set()
    for i, e in enumerate(k.exports):
        if k.clsname(e) != 'Function': continue
        d = k.data[i]; vals = [struct.unpack_from('<i', d, o)[0] for o in range(0, len(d) - 3)]
        if not imp.intersection(vals): continue
        who |= {props[v] for v in vals if v in props and not props[v].startswith(('CallFunc', 'K2Node', 'Temp_'))}
    return who


# ---- The rules ----

class Edit:
    def __init__(self, slot, mn, mx, off, cls): self.slot, self.mn, self.mx, self.off, self.cls = slot, mn, mx, off, cls


class Rules:
    """the profile's exceptions (game.tsv ue_ui_* rows) and what the first pass learned of every class"""
    def __init__(self, g=None):
        self.rigid, self.links, self.zones, self.script_ok = set(), {}, {}, set()
        for v in (g.values('ue_ui_rigid') if g else []): self.rigid.add(v[0])
        for v in (g.values('ue_ui_link') if g else []): self.links.setdefault(v[0], {})[v[1]] = v[2]
        for v in (g.values('ue_ui_zone') if g else []): self.zones[(v[0], v[1])] = float(v[2])
        for v in (g.values('ue_ui_script_ok') if g else []): self.script_ok.add(v[0])
        self.keep = collections.defaultdict(frozenset)   # ue_ui_keep <widget package> <piece>: left as the game lays it out (its code places pieces by it)
        for v in (g.values('ue_ui_keep') if g else []): self.keep[v[0]] = self.keep[v[0]] | {v[1]}
        # ue_ui_top <widget package> <frame>: a 16:9 frame whose script puts a cursor on a list from top-left offsets, so its pieces cannot take other anchors:
        # the frame keeps its 16:9 layout as one piece, set against the window's top (the Arcade course select: its title at the top, the course window under it)
        self.top = collections.defaultdict(frozenset)
        for v in (g.values('ue_ui_top') if g else []): self.top[v[0]] = self.top[v[0]] | {v[1]}
        self.line = None   # ue_ui_bottom_line <line> <up to>: the game draws its help bar at a fraction of the window's height, not against its bottom edge
        for v in (g.values('ue_ui_bottom_line') if g else []): self.line = (float(v[0]), float(v[1]))
        self.use = collections.defaultdict(collections.Counter); self.screen = {}; self.scripted = set(); self.framew = set()

    def bottom(self, zy, y1):
        """the bottom edge, or for a piece that ends above the help bar at 16:9 (y1 within the profile's up-to fraction) the help bar's line, which the game keeps
        at the same fraction of the window: anchored there, the piece keeps its distance above the bar at any height (anchored at the bottom edge, the character
        select's roster slid under the bar's text)"""
        if zy == 1.0 and self.line and y1 <= self.line[1] * FH: return self.line[0]
        return zy


def survey(assets, rules):
    """first pass: which classes are whole screens (never set in a smaller slot, or set centred and sized by content while their own root is a screen), which place
    pieces by position"""
    for a in assets:
        for root, cn, _ in a.main_trees():
            if cn not in rules.screen: rules.screen[cn] = a.screen_root(root)
            if a.centre_designed(root): rules.framew.add(cn)
        if a.funcs & POS_CALLS: rules.scripted.add(a.path.rsplit('/', 1)[-1] + '_C')
    for a in assets:
        roots = {r for r, _ in a.trees}
        for c, s in a.slots.items():
            wc = a.wcls(c)
            if not (wc and wc.endswith('_C')): continue
            ps = a.slots.get(s.parent)
            full_parent = s.parent in roots or (ps is not None and isfull(box(ps, P0)))
            if full_parent and centred_auto(s): rules.use[wc]['centred'] += 1; continue
            rules.use[wc]['full' if isfull(box(s, P0) if full_parent else None) else 'small'] += 1
    for cn, c in rules.use.items():
        if c.get('centred'): c['full' if rules.screen.get(cn) else 'small'] += c.pop('centred')


def plan(a, rules, short):
    """the edits of one package: [Edit], and a log [(depth, piece, what, box)]"""
    k = a.k; edits, log = [], []; tree_of = {outer: root for root, outer in a.trees}
    scripted = bool(a.funcs & POS_CALLS)
    rigid = scripted and short in rules.rigid
    touched = frozenset(codewho(a)) if scripted and not rigid and short not in rules.script_ok else frozenset()
    touched |= rules.keep.get(short, frozenset())
    tops = rules.top.get(short, frozenset())
    links = rules.links.get(short, {})
    cur = [None, None]   # the class export and name the current tree belongs to

    def add(e, dep, name, what, b):
        e.cls = cur[0]; s = e.slot
        if (e.mn, e.mx) != (tuple(s.mn), tuple(s.mx)) or any(abs(u - v) > 0.01 for u, v in zip(e.off, s.off)):
            edits.append(e); log.append((dep, name, what, b))

    def keep_x(s):   # the horizontal part of a slot as it is: (anchor min x, anchor max x, left, right)
        return s.mn[0], s.mx[0], s.off[0], s.off[2]

    def collect(w, B, full, dep, seen, items):
        if w in seen: return
        seen = seen | {w}
        for s in a.kids.get(w, []):
            c = s.content; b = box(s, B) if B else None; cfull = False; name = a.wname(c)
            if name in touched: log.append((dep, name, 'kept: its script places it', b)); continue
            if name in tops and s.cls == 'CanvasPanelSlot' and b is not None and full:
                h_ = b[3] - b[1]; mnx, mxx, ox0, ox1 = keep_x(s)
                add(Edit(s, (mnx, 0.0), (mxx, 0.0), (ox0, b[1] - B[1] + s.al[1] * h_, ox1, h_), None), dep, name, 'a 16:9 frame against the top, as one piece', b)
                continue
            if s.cls == 'CanvasPanelSlot' and full and a.wcls(c) in rules.framew and not (b is not None and isfull((b[0] - B[0], b[1] - B[1], b[2] - B[0], b[3] - B[1]))):
                add(Edit(s, (0.0, 0.0), (1.0, 1.0), (0.0, 0.0, 0.0, 0.0), None), dep, name, 'laid out from a whole frame centre: over the window', b)
                cfull = True; b = B
            elif s.cls == 'CanvasPanelSlot' and full:
                if b is not None:
                    w_, h_ = b[2] - b[0], b[3] - b[1]; rb = (b[0] - B[0], b[1] - B[1], b[2] - B[0], b[3] - B[1])
                    fy = near(h_, FH) and near(rb[1], 0); art = a.image_art(c)
                    shifted = near(h_, FH) and not fy
                    gb = rb
                    if shifted:   # set off from the frame: it moves as one piece, by where its content is
                        cu = None
                        for q in a.kids.get(c, []) or a.kids.get(tree_of.get(c), []):   # its own pieces, or its widget tree's (a user widget)
                            qb = box(q, b)
                            if qb is None or q.auto or qb[2] - qb[0] < 1 or qb[3] - qb[1] < 1 or qb[2] - qb[0] >= 0.9 * FW or qb[3] - qb[1] >= 0.9 * FH: continue
                            qb = (qb[0] - B[0], qb[1] - B[1], qb[2] - B[0], qb[3] - B[1])
                            cu = qb if cu is None else (min(cu[0], qb[0]), min(cu[1], qb[1]), max(cu[2], qb[2]), max(cu[3], qb[3]))
                        if cu: gb = (rb[0], cu[1], rb[2], cu[3])
                    point = w_ < 1 or h_ < 1
                    if point and c in tree_of:
                        # a zero-sized widget whose own pieces are laid out around it (the mode title: set at the frame's centre, its bar drawn 1920 left and
                        # 1080 up from there, at the frame's top left): it goes by where its pieces are, not by its point
                        cu = None
                        for q in a.kids.get(tree_of[c], []):
                            qb = box(q, b)
                            if qb is None or qb[2] - qb[0] < 1 or qb[3] - qb[1] < 1 or qb[3] - qb[1] >= 0.9 * FH: continue
                            qb = (qb[0] - B[0], qb[1] - B[1], qb[2] - B[0], qb[3] - B[1])
                            cu = qb if cu is None else (min(cu[0], qb[0]), min(cu[1], qb[1]), max(cu[2], qb[2]), max(cu[3], qb[3]))
                        if cu: gb, shifted, point = cu, True, False
                    items.append(dict(s=s, rb=gb, fb=rb, w=w_, h=h_, fy=fy, art=art, dep=dep, name=name, auto=point, shifted=shifted, cls=a.wcls(c)))
                    cfull = fy and near(w_, FW) and near(rb[0], 0) and not art
                elif centred_auto(s) and rules.screen.get(a.wcls(c)) and rules.use.get(a.wcls(c), {}).get('small', 0) == 0:
                    add(Edit(s, (0.0, 0.0), (1.0, 1.0), (0.0, 0.0, 0.0, 0.0), None), dep, name, 'centred screen widget: over the window', B)
                    cfull = True; b = B
                elif s.auto and s.mn == s.mx:
                    L, T, R, Bo = s.off; px = s.mn[0] * FW + L; py = s.mn[1] * FH + T
                    items.append(dict(s=s, rb=(px, py, px, py), w=0, h=0, fy=False, art=False, dep=dep, name=name, auto=True, cls=a.wcls(c)))
            elif s.cls in ('OverlaySlot', 'BorderSlot') and full and s.ha in (None, 'HAlign_Fill') and s.va in (None, 'VAlign_Fill') and s.pad is None:
                cfull = True; b = B
            nb = b if cfull or (b is not None and s.cls == 'CanvasPanelSlot') else (B if s.cls in ('OverlaySlot', 'BorderSlot') else None)
            collect(c, nb, cfull, dep + 1, seen, items)
            if c in tree_of: collect(tree_of[c], b if cfull else None, cfull, dep + 2, seen, items)

    def big(it):
        q = it['rb']; return it['fy'] or (not it.get('shifted') and (q[2] - q[0] >= 0.9 * FW or q[3] - q[1] >= 0.9 * FH))

    def is_row(it):   # a short entry the frame's width (the team list's rows are 3840x512): too wide to link pieces, but a list with its likes
        q = it['rb']; return not it['fy'] and not it['auto'] and q[2] - q[0] >= 0.9 * FW and q[3] - q[1] < 0.4 * FH

    def decide(items):
        n = len(items); grp = list(range(n))
        def fnd(x):
            while grp[x] != x: grp[x] = grp[grp[x]]; x = grp[x]
            return x
        sm = [i for i in range(n) if not big(items[i]) and not items[i]['auto']]
        for x1 in range(len(sm)):
            for x2 in range(x1 + 1, len(sm)):
                i1, i2 = sm[x1], sm[x2]; b1, b2 = items[i1]['rb'], items[i2]['rb']
                w1, w2, h1, h2 = b1[2] - b1[0], b2[2] - b2[0], b1[3] - b1[1], b2[3] - b2[1]
                col = near(b1[0], b2[0], 4) and near(b1[2], b2[2], 4) and max(b1[1], b2[1]) - min(b1[3], b2[3]) <= 0.6 * max(h1, h2)   # a list
                row = near(b1[1], b2[1], 4) and near(b1[3], b2[3], 4) and max(b1[0], b2[0]) - min(b1[2], b2[2]) <= 0.6 * max(w1, w2)   # a line
                alike = 0.5 <= w1 / w2 <= 2 and 0.5 <= h1 / h2 <= 2   # a grid's cells, a cluster's pieces: of a size (a big panel's empty corner is no link)
                close = alike and max(b1[1], b2[1]) - min(b1[3], b2[3]) <= 0.5 * min(h1, h2) and max(b1[0], b2[0]) - min(b1[2], b2[2]) <= 0.5 * min(w1, w2)
                ov = max(0.0, min(b1[2], b2[2]) - max(b1[0], b2[0])) * max(0.0, min(b1[3], b2[3]) - max(b1[1], b2[1]))
                # the smaller lies on the larger (a window's title on its panel), not on a screen-sized layer (the lobby's hidden chat window holds every corner piece)
                inside = ov >= 0.6 * min(w1 * h1, w2 * h2) and max(w1 * h1, w2 * h2) <= 0.4 * FW * FH
                if col or row or close or inside: grp[fnd(i1)] = fnd(i2)
        rows = [i for i in range(n) if not items[i]['fy'] and not items[i]['auto'] and items[i]['rb'][3] - items[i]['rb'][1] < 0.4 * FH]   # list entry candidates
        for x1 in range(len(rows)):   # entries of one kind and size under each other, an entry and a half apart at most: one list (the team list was cut in three, a tournament bracket in two)
            for x2 in range(x1 + 1, len(rows)):
                b1, b2 = items[rows[x1]]['rb'], items[rows[x2]]['rb']; h = b1[3] - b1[1]
                if items[rows[x1]].get('cls') == items[rows[x2]].get('cls') and near(h, b2[3] - b2[1], 4) and near(b1[0], b2[0], 4) and near(b1[2], b2[2], 4) and max(b1[1], b2[1]) - min(b1[3], b2[3]) <= 1.5 * h:
                    grp[fnd(rows[x1])] = fnd(rows[x2])
        pts = [i for i in range(n) if items[i]['auto'] and not (items[i]['w'] or items[i]['h'])]
        for x1 in range(len(pts)):   # auto-sized entries of one kind set at one x, under each other (the bracket's entry names): one list
            for x2 in range(x1 + 1, len(pts)):
                p1, p2 = items[pts[x1]], items[pts[x2]]
                if p1.get('cls') and p1.get('cls') == p2.get('cls') and near(p1['rb'][0], p2['rb'][0], 4) and 0 < abs(p1['rb'][1] - p2['rb'][1]) <= 0.15 * FH:
                    grp[fnd(pts[x1])] = fnd(pts[x2])
        for i in range(n):   # an auto-sized piece joins the group whose box holds its anchor point
            if not items[i]['auto']: continue
            px, py = items[i]['rb'][:2]
            for j in sm:
                q = items[j]['rb']; mx_, my_ = 0.1 * (q[2] - q[0]), 0.1 * (q[3] - q[1])
                if (q[2] - q[0]) * (q[3] - q[1]) > 0.4 * FW * FH: continue   # a screen-sized piece holds every point: no link
                if q[0] - mx_ <= px <= q[2] + mx_ and q[1] - my_ <= py <= q[3] + my_: grp[fnd(i)] = fnd(j); break
        uni = {}
        for i in range(n):
            if (big(items[i]) and not (is_row(items[i]) and any(fnd(j) == fnd(i) for j in rows if j != i))) or items[i]['auto']: continue
            r = fnd(i); b = items[i]['rb']; u = uni.get(r)
            uni[r] = b if u is None else (min(u[0], b[0]), min(u[1], b[1]), max(u[2], b[2]), max(u[3], b[3]))
        sized = set(uni)
        for i in pts:   # a list of auto-sized entries only: the span of their points
            r = fnd(i)
            if r in sized or sum(1 for j in pts if fnd(j) == r) < 2: continue
            b = items[i]['rb']; u = uni.get(r); uni[r] = b if u is None else (min(u[0], b[0]), min(u[1], b[1]), max(u[2], b[2]), max(u[3], b[3]))
        if os.environ.get('UE_UI_DEBUG'):
            gs = collections.defaultdict(list)
            for i in range(n): gs[fnd(i)].append(items[i]['name'])
            for r, m in gs.items():
                if len(m) > 1: print('   group', [round(v) for v in uni.get(r, (0, 0, 0, 0))], m[:14], len(m))
        # a group that spreads over most of the height around a piece set on the frame's middle (the battle's READY / FIGHT: its rings centred, an editor guide
        # rectangle in the top left linking them to the top) is laid out about the middle: it stays there
        mid = set()
        for i in range(n):
            q = items[i]['rb']; u = uni.get(fnd(i))
            if u and u[3] - u[1] >= 0.6 * FH and abs((q[1] + q[3]) * 0.5 - FH * 0.5) <= 0.02 * FH: mid.add(fnd(i))
        def gzone(i, ub):
            return 0.5 if fnd(i) in mid else rules.bottom(zone(ub[1], ub[3], FH), ub[3])
        fycls = {it.get('cls') for it in items if it['fy'] and not it['art'] and (it.get('cls') or '').endswith('_C')}   # user widgets only
        for i, it in enumerate(items):
            s = it['s']; b = it['rb']; ub = uni.get(fnd(i), b); L, T, R, Bo = s.off
            mnx, mxx, ox0, ox1 = keep_x(s)
            fix = rules.zones.get((cur[1], it['name']))
            if it['auto'] and not (it['w'] or it['h']) and s.auto:
                py = b[1]
                zy = fix if fix is not None else gzone(i, ub) if ub != b else rules.bottom(0.0 if py <= 0.25 * FH else 1.0 if py >= 0.75 * FH else 0.5, py)
                add(Edit(s, (mnx, zy), (mxx, zy), (ox0, py - zy * FH, ox1, Bo), None), it['dep'], it['name'], f'auto: anchored at {zy}', b); continue
            if it.get('shifted'): b = it['fb']
            if it['fy'] and it['art'] and isfull(b): log.append((it['dep'], it['name'], 'a 16:9 picture: kept (the host covers)', b)); continue
            u = uni.get(fnd(i))
            if it.get('shifted') and fix is None and it.get('cls') in fycls:
                # a copy of a frame set off by a little (the battle's info messages stack 120 apart): it moves with the frame, its offset kept
                mny, mxy, oy0, oy1 = 0.0, 1.0, b[1], FH - b[3]
            elif it['fy'] and not it['art']:
                mny, mxy, oy0, oy1 = 0.0, 1.0, b[1], FH - b[3]
            elif fix is None and is_row(it) and u and u[1] <= 0.02 * FH and u[3] >= 0.98 * FH:
                # a list of strips over the whole height (the tournament's background bands): each keeps its share of the window's height
                mny, mxy, oy0, oy1 = b[1] / FH, b[3] / FH, 0.0, 0.0
            else:
                zy = fix if fix is not None else gzone(i, ub)
                mny = mxy = zy; oy0 = b[1] - zy * FH + s.al[1] * it['h']; oy1 = it['h']
            add(Edit(s, (mnx, mny), (mxx, mxy), (ox0, oy0, ox1, oy1), None), it['dep'], it['name'], f'anchored {mny}-{mxy}', b)

    def rigid_frames(root):
        """a ue_ui_rigid screen: only its frames move, each as one piece, to the zone of its content (a linked frame with its leader); a whole-screen widget of
        another class in it that no script places follows the rules"""
        fr = {}
        for s in a.kids.get(root, []):
            b = box(s, P0); c = s.content
            if s.cls != 'CanvasPanelSlot' or b is None or not isfull(b) or a.image_art(c): continue
            wc = a.wcls(c)
            if wc and wc.endswith('_C') and wc not in rules.scripted and c in tree_of:
                mnx, mxx, ox0, ox1 = keep_x(s)
                add(Edit(s, (mnx, 0.0), (mxx, 1.0), (ox0, 0.0, ox1, 0.0), None), 1, a.wname(c), 'screen widget: over the window', b)
                items = []; collect(tree_of[c], P0, True, 2, frozenset(), items); decide(items); continue
            u = None
            for q in a.kids.get(c, []):
                qb = box(q, b)
                if qb is None or q.auto or qb[2] - qb[0] >= 0.9 * FW or qb[3] - qb[1] >= 0.9 * FH or qb[2] - qb[0] < 1 or qb[3] - qb[1] < 1: continue
                u = qb if u is None else (min(u[0], qb[0]), min(u[1], qb[1]), max(u[2], qb[2]), max(u[3], qb[3]))
            fr[a.wname(c)] = (s, b, u)
        for name, (s, b, u) in fr.items():
            if links.get(name) in fr: u = fr[links[name]][2]
            if u is None: continue
            zy = rules.bottom(zone(u[1], u[3], FH), u[3])
            if zy == 0.5: continue
            mnx, mxx, ox0, ox1 = keep_x(s)
            add(Edit(s, (mnx, zy), (mxx, zy), (ox0, b[1] - zy * FH + s.al[1] * (b[3] - b[1]), ox1, b[3] - b[1]), None), 1, name, f'frame as one piece: anchored at {zy}', b)

    for root, cn, gexp in a.main_trees():
        full = cn in rules.framew or rules.use.get(cn, {}).get('small', 0) == 0 and a.screen_root(root)
        cur[0], cur[1] = gexp, cn
        if rigid:
            if full: rigid_frames(root)
            continue
        items = []; collect(root, P0, full, 1, frozenset(), items); decide(items)
    return edits, log


# ---- Applying ----

def set_layout(k, e):
    L, T, R, B = e.off
    marg = [k.mk(n, 'FloatProperty', struct.pack('<f', v)) for n, v in (('Left', L), ('Top', T), ('Right', R), ('Bottom', B))]
    anc = [k.mk('Minimum', 'StructProperty', struct.pack('<2f', *e.mn), 'Vector2D'), k.mk('Maximum', 'StructProperty', struct.pack('<2f', *e.mx), 'Vector2D')]
    val = k.ser([k.mk('Offsets', 'StructProperty', k.ser(marg), 'Margin'), k.mk('Anchors', 'StructProperty', k.ser(anc), 'Anchors'),
                 k.mk('Alignment', 'StructProperty', struct.pack('<2f', *e.slot.al), 'Vector2D')])
    props, trail = k.props(e.slot.i)
    for q in props:
        if q.name == 'LayoutData': q.kids = None; q.val = val; break
    else: props.insert(0, k.mk('LayoutData', 'StructProperty', val, 'AnchorData'))
    k.set_props(e.slot.i, props, trail)


def axis_map(s, e):
    """the vertical offsets after the edit as linear maps of the old ones: [(coef top, coef bottom, constant) for top, for bottom]"""
    ax, F = 1, FH
    if s.mn[ax] == s.mx[ax]: e0 = (1.0, -s.al[ax], s.mn[ax] * F); e1 = (1.0, 1.0 - s.al[ax], s.mn[ax] * F)   # the box's top and bottom
    else: e0 = (1.0, 0.0, s.mn[ax] * F); e1 = (0.0, -1.0, s.mx[ax] * F)
    if e.mn[ax] == e.mx[ax]:
        z, al = e.mn[ax], s.al[ax]
        n0 = tuple((1 - al) * e0[j] + al * e1[j] for j in range(3)); n0 = (n0[0], n0[1], n0[2] - z * F)
        n1 = tuple(e1[j] - e0[j] for j in range(3))
    else: n0 = (e0[0], e0[1], e0[2] - e.mn[ax] * F); n1 = (-e1[0], -e1[1], e.mx[ax] * F - e1[2])
    return n0, n1


def _ev(keys, t, base):
    if not keys: return base
    if t <= keys[0][3]: return keys[0][4]
    for p, q in zip(keys, keys[1:]):
        if p[3] <= t <= q[3]: return p[4] + (q[4] - p[4]) * ((t - p[3]) / (q[3] - p[3]) if q[3] > p[3] else 0.0)
    return keys[-1][4]


def anim_tracks(k):
    """{animated slot's content widget: [(animation export, margin track export)]}"""
    out = collections.defaultdict(list)
    for i, e in enumerate(k.exports):
        if k.clsname(e) != 'WidgetAnimation': continue
        m = sprops(k.props(i)[0])
        if 'AnimationBindings' not in m or 'MovieScene' not in m: continue
        g2w = {}
        for el in struct_array(k, m['AnimationBindings']):
            mm = sprops(el)
            if 'SlotWidgetName' in mm and k.fname(mm['SlotWidgetName'].val, 0) != 'None': g2w[mm['AnimationGuid'].val] = k.fname(mm['WidgetName'].val, 0)
        mm = sprops(k.props(i32(m['MovieScene']) - 1)[0])
        for el in struct_array(k, mm['ObjectBindings']) if 'ObjectBindings' in mm else []:
            em = sprops(el)
            if em['ObjectGuid'].val in g2w and 'Tracks' in em:
                for t in obj_array(em['Tracks']):
                    if k.clsname(k.exports[t - 1]) == 'MovieSceneMarginTrack': out[g2w[em['ObjectGuid'].val]].append((i, t))
    return out


def fix_anims(k, edits):
    """the margin keys of re-anchored slots, mapped like their base offsets (same key count: the precompiled template takes them in place, in curve order)"""
    by = {}
    for e in edits: by.setdefault((e.cls, k.exports[e.slot.content - 1]['name']), e)
    n = 0; missed = []
    for wn, lst in anim_tracks(k).items():
        for wa, t in lst:
            o = k.exports[wa]['outer']
            while o > 0 and k.clsname(k.exports[o - 1]) != 'WidgetBlueprintGeneratedClass': o = k.exports[o - 1]['outer']
            e = by.get((o, wn))
            if not e: continue
            s = e.slot; maps = axis_map(s, e); base = {'TopCurve': s.off[1], 'BottomCurve': s.off[3]}
            reps = []
            for sct in obj_array(sprops(k.props(t - 1)[0])['Sections']):
                sp, trail = k.props(sct - 1); sm = sprops(sp)
                cur = {c: curve_keys(k, sm[c]) if c in sm else [] for c in ('TopCurve', 'BottomCurve')}
                for c in [q.name for q in sp if q.name in cur]:
                    if not cur[c]: continue
                    which = 0 if c == 'TopCurve' else 1; other = 'BottomCurve' if which == 0 else 'TopCurve'; co = maps[which]
                    new = []
                    for x in cur[c]:
                        y = list(x); ov = _ev(cur[other], x[3], base[other]); tv, bv = (x[4], ov) if which == 0 else (ov, x[4])
                        y[4] = co[0] * tv + co[1] * bv + co[2]; tc = co[which]; y[5] = tc * x[5]; y[7] = tc * x[7]; new.append(y)
                    old = b''.join(struct.pack(KEYF, *x) for x in cur[c]); nb = b''.join(struct.pack(KEYF, *x) for x in new)
                    reps.append((old, nb))
                    km = sprops(k.descend(sm[c])); kv = bytearray(km['Keys'].val); kv[53:53 + len(nb)] = nb; km['Keys'].val = bytes(kv)
                k.set_props(sct - 1, sp, trail)
            d = bytearray(k.data[wa]); pos = 0
            for old, nb in reps:
                j = d.find(old, pos)
                if j < 0: missed.append(wn); continue
                d[j:j + len(old)] = nb; pos = j + len(nb)
            k.data[wa] = bytes(d); n += 1
    return n, missed


# ---- The overlay ----

def stamp(tool_bytes, game_tsv_bytes):
    """what the overlay is made from besides the game's files: this tool and the profile's ue_ui rows (the launcher computes the same from its tools.zip, PackCheck,
    and asks for a Prepare when the pack's differs)"""
    rows = [l.strip() for l in game_tsv_bytes.decode('utf-8').replace('\r', '').split('\n') if l.startswith('ue_ui')]
    return hashlib.sha256(tool_bytes.replace(b'\r\n', b'\n') + b'\0' + '\n'.join(rows).encode('utf-8')).hexdigest()[:16]


def layout_row(g):
    v = g.values('ue_ui_layout')
    if not v or len(v[0]) < 3: raise Error(f'{g.id}: ue_ui_layout takes <pak RomFS path> <UI folder in the pak> <patch pak name>')
    return v[0][0], v[0][1].rstrip('/') + '/', v[0][2]


def also_rows(g):
    """ue_ui_also <package path in the pak, no .uasset>: a widget package outside the UI folder that the rules lay out as well"""
    return frozenset(v[0] for v in g.values('ue_ui_also'))


def short_name(path, ui):
    """a package's name in the profile's rows: its path under the UI folder, or its whole path for one outside it"""
    return path[len(ui):] if path.startswith(ui) else path


def load_assets(pak, ui, also=()):
    """the widget packages under the UI folder, and those the profile's ue_ui_also rows name elsewhere (the loading icon: Shared/StaticResource/DB_load)"""
    out = []
    for n in sorted(pak.e):
        if (n.startswith(ui) or n[:-7] in also) and n.endswith('.uasset') and n[:-7] + '.uexp' in pak.e and '/tex/' not in n.lower():
            try: out.append(Asset(pak, n[:-7]))
            except (Error, struct.error, IndexError, KeyError, ValueError, UnicodeDecodeError): pass   # not a cooked widget package of this kind: left as it is
    return out


def make(root, out, g):
    """the overlay into <out>/<pak folder>/<name>, then <out>/ue_ui_aspect.tsv (last: a folder without it is unfinished) → (packages, edits, animations)"""
    pak_path, ui, name = layout_row(g)
    src = os.path.join(root, pak_path)
    if not romfs.exists(src): raise Error(f'{src}: missing (the profile\'s ue_ui_layout names it)')
    pak = Pak(src); rules = Rules(g)
    assets = [a for a in load_assets(pak, ui, also_rows(g)) if any(cn.endswith('_C') for cn in a.gen)]
    if not assets: raise Error(f'{pak_path}: no widget package under {ui}')
    survey(assets, rules)
    entries = []; ne = na = 0; missed = []
    for a in assets:
        short = short_name(a.path, ui)
        edits, _ = plan(a, rules, short)
        if not edits: continue
        n, m = fix_anims(a.k, edits); na += n; missed += m
        for e in edits: set_layout(a.k, e)
        ua, ue = a.k.build(); entries += [(a.path + '.uasset', ua), (a.path + '.uexp', ue)]; ne += len(edits)
    if missed: print(f'[YELLOW] ue_ui_aspect: the precompiled copy of an animation of {", ".join(sorted(set(missed)))} not found: that slide uses its old keys', flush=True)
    out = Path(out); (out / MANIFEST).unlink(missing_ok=True)
    dst = out / Path(pak_path).parent / name; dst.parent.mkdir(parents=True, exist_ok=True)
    tmp = dst.with_name(dst.name + '.partial'); write_pak(entries, tmp); os.replace(tmp, dst)
    st = os.stat(src)
    tmp = out / (MANIFEST + '.partial')
    key = stamp(Path(__file__).read_bytes(), (g.dir / 'game.tsv').read_bytes())
    tmp.write_text(f'stamp\t{key}\nsource\t{pak_path}\t{st.st_size}\npak\t{dst.relative_to(out).as_posix()}\t{dst.stat().st_size}\npackages\t{len(entries) // 2}\nedits\t{ne}\nanimations\t{na}\n', encoding='utf-8')
    os.replace(tmp, out / MANIFEST)
    return len(entries) // 2, ne, na


def main():
    ap = argparse.ArgumentParser(description='UI at the window\'s shape: the game\'s widget packages re-anchored, as a RomFS overlay with a patch pak')
    ap.add_argument('romfs', help='the RomFS: a folder, a RomFS image, or <file>.nup:update/<version>/romfs')
    ap.add_argument('out', nargs='?', help='the overlay folder')
    ap.add_argument('--game', help='the profile (default: DM_GAME)')
    ap.add_argument('--plan', help='print what the rules decide for this widget package (path under the UI folder, or a ue_ui_also path; no .uasset) and stop')
    a = ap.parse_args()
    import game
    g = game.load(a.game)
    try:
        if a.plan:
            pak_path, ui, _ = layout_row(g); pak = Pak(os.path.join(a.romfs, pak_path)); rules = Rules(g)
            assets = [x for x in load_assets(pak, ui, also_rows(g)) if any(cn.endswith('_C') for cn in x.gen)]; survey(assets, rules)
            x = next((x for x in assets if short_name(x.path, ui) == a.plan), None)
            if x is None: raise Error(f'{ui}{a.plan}: no such widget package')
            edits, log = plan(x, rules, a.plan)
            for dep, n, what, b in log: print('  ' * dep + f'{n}: {what}' + (f' {tuple(round(v) for v in b)}' if b else ''))
            print(f'{len(edits)} edits'); return
        if not a.out: ap.error('the overlay folder is needed')
        p, e, n = make(a.romfs, a.out, g)
        print(f'ue_ui_aspect: {p} packages, {e} slots re-anchored, {n} animations mapped → {a.out}')
    except Error as e: sys.exit(f'[RED] {e}')


if __name__ == '__main__':
    main()
