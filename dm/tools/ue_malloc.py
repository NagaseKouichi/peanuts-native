#!/usr/bin/env python3
"""Unreal Engine 4 / 5's FMallocBinned3 in any module, found by what the engine itself holds, without a build ID: patch_nso.py cuts the call of its constructor and puts observation
gate OBS_UE_MALLOC on that call, and the host gives the object its own allocator's vtable there (dm/host/hle_uemalloc.c). The constructor reserves 37 GB of address space for its
pools (74 of 512 MB), which an iPhone cannot give.

The chain, each link unique or nothing is cut:
- the allocator's name, the UTF-16 string "Binned3" (TEXT("Binned3"); it starts a string), in ro;
- its getter, GetDescriptiveName: adrp x0 + add x0 of the string, then ret;
- the one data word holding the getter (the module's relative relocations applied), a slot of the vtable. Its primary header has a zero offset to top and either zero RTTI or relocated
  RTTI naming FMallocBinned3 (PEANUTS). The getter's
  slot number names the slot layout: 19 for Unreal Engine 4.26 and 4.27, 22 for UE 5, 26 for UE 5.6 (hle_uemalloc.c); any other stops the chain with a [RED] line;
- the constructor: the one function other than the vtable's two destructors that stores the vtable's address (adrp + add, then str to [xN]);
- its one call site, a bl (no b to it): x0 there is the object, already made (GCreateMalloc mallocs it, or a bss object in nninitStartup).
Checked on the five Unreal 4 / 5 mains on the game drive (OCTOPATH TRAVELER 0 and II, DRAGON QUEST VII Reimagined, Pikmin 4, FINAL FANTASY RESONANCE), which gave the call sites of their
registered cuts. Unreal Engine 3 (Batman: Arkham Knight) inlines the constructor; its cut stays its build's (its patches.py).
Usage on its own: ue_malloc.py <module>... (what the chain finds in each)"""
import re, struct, sys, os

LAYOUTS = {17: 'Unreal Engine 4.20', 19: 'Unreal Engine 4.26 / 4.27', 22: 'Unreal Engine 5', 26: 'Unreal Engine 5.6'}   # PEANUTS(upstream-candidate): slot 17 (UE 4.20); the getter's slot → the slot layouts of hle_uemalloc.c
NAME = 'Binned3'.encode('utf-16-le') + b'\0\0'
RET, NOP = 0xD65F03C0, 0xD503201F

def relocated(img):
    """{offset: value} of the image's relative relocations (RELA R_AARCH64_RELATIVE and RELR, whose addend is in place); a word not in it holds its value in place"""
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from loader_census import got_values
    return got_values(img)

def adrp_page(w, pc):
    imm = ((((w >> 5) & 0x7FFFF) << 2) | ((w >> 29) & 3)) << 12
    if imm & (1 << 32): imm -= 1 << 33
    return (pc & ~0xFFF) + imm
def is_adrp(w, rd=None): return (w & 0x9F000000) == 0x90000000 and (rd is None or w & 31 == rd)

def find(img, text_end, ro_off, data_off):
    """(call site, vtable, the getter's slot, reason) when the chain holds; (None, None, None, why not) otherwise, with why starting '[RED] ' when the allocator is there but cannot
    be replaced (its pools would take the address space)"""
    word = lambda a: struct.unpack_from('<I', img, a)[0]
    s = -1; names = []
    while True:
        s = img.find(NAME, s + 1, data_off)
        if s < 0: break
        if s >= ro_off and s % 2 == 0 and (s == ro_off or img[s - 2:s] == b'\0\0'): names.append(s)
    if not names: return None, None, None, 'no FMallocBinned3 name'
    if len(names) > 1: return None, None, None, f'[RED] {len(names)} FMallocBinned3 names: ' + ', '.join(f'{x:#x}' for x in names)
    s = names[0]
    tail = struct.pack('<II', 0x91000000 | (s & 0xFFF) << 10, RET)   # add x0, x0, #lo; ret
    getters, a = [], -1
    while True:
        a = img.find(tail, a + 1, text_end)
        if a < 0: break
        if a % 4 == 0 and a >= 4 and is_adrp(word(a - 4), 0) and adrp_page(word(a - 4), a - 4) == s & ~0xFFF: getters.append(a - 4)
    if len(getters) != 1: return None, None, None, f'[RED] FMallocBinned3 name at {s:#x}: {len(getters)} getters'
    g = getters[0]
    rel = relocated(img)
    value = lambda a: rel.get(a, struct.unpack_from('<Q', img, a)[0])
    slots = [o for o, v in rel.items() if v == g and o >= data_off]
    a = data_off - 8
    while True:   # values in place (a module without relative relocations, or RELR)
        a = img.find(struct.pack('<Q', g), a + 8)
        if a < 0: break
        if a % 8 == 0 and a not in slots: slots.append(a)
    if len(slots) != 1: return None, None, None, f'[RED] FMallocBinned3 getter at {g:#x}: {len(slots)} vtable slots'
    is_code = lambda v: 0 < v < text_end and v % 4 == 0
    vt = slots[0]
    while vt - 8 >= data_off and is_code(value(vt - 8)): vt -= 8
    slot = (slots[0] - vt) // 8
    # PEANUTS(upstream-candidate): the primary vtable can carry Itanium RTTI when the build enables it.
    if vt < 16 or value(vt - 16) != 0:
        return None, None, None, f'[RED] FMallocBinned3 vtable at {vt:#x}: no zero offset to top before it'
    rtti = value(vt - 8)
    if rtti:
        type_name = rel.get(rtti + 8) if vt - 8 in rel and data_off <= rtti <= len(img) - 16 and rtti % 8 == 0 else None
        if type_name is None or type_name < ro_off or not img.startswith(b'14FMallocBinned3\0', type_name, data_off):
            return None, None, None, f'[RED] FMallocBinned3 vtable at {vt:#x}: RTTI does not name FMallocBinned3'
    if slot not in LAYOUTS: return None, None, None, f'[RED] FMallocBinned3 vtable at {vt:#x}: the name getter is slot {slot}, a slot layout the host does not know'
    dtors = {value(vt), value(vt + 8)}
    # Direct calls and jumps in the text: bl (top bits 100101) and b (000101), by target
    bl, b = {}, {}
    for m in re.finditer(rb'[\x94-\x97\x14-\x17]', img[:text_end]):
        a = m.start() - 3
        if a % 4: continue
        w = word(a); t = a + (((w & 0x3FFFFFF) ^ 0x2000000) - 0x2000000) * 4
        (bl if w >> 26 == 0x25 else b).setdefault(t, []).append(a)
    # Stores of the vtable's address: add xD, xN, #lo (after an adrp xN of its page), then str xD, [xM]
    lo = vt & 0xFFF
    pat = re.compile(rb'(?=(?s:..)' + re.escape(bytes([lo >> 6])) + rb'\x91)')   # a lookahead: an unaligned match must not hide an aligned one
    ctors = set()
    for m in pat.finditer(img[:text_end]):
        a = m.start()
        if a % 4: continue
        w = word(a)
        if (w >> 10) & 0xFFF != lo: continue
        n, d = (w >> 5) & 31, w & 31
        if not any(is_adrp(word(p), n) and adrp_page(word(p), p) == vt & ~0xFFF for p in range(max(0, a - 32), a, 4)): continue
        if not any((word(q) & 0xFFFFFC1F) == 0xF9000000 | d for q in range(a + 4, min(text_end, a + 48), 4)): continue   # str xD, [xM]
        start = max((t for t in list(bl) + list(b) + list(dtors) if t <= a), default=None)
        if start is None or any(word(q) == RET for q in range(start, a, 4)): return None, None, None, f'[RED] FMallocBinned3 vtable at {vt:#x}: no function start for its store at {a:#x}'
        if start not in dtors: ctors.add(start)
    if len(ctors) != 1: return None, None, None, f'[RED] FMallocBinned3 vtable at {vt:#x}: {len(ctors)} constructors (' + ', '.join(f'{x:#x}' for x in sorted(ctors)) + ')'
    c = ctors.pop()
    calls = tuple(bl.get(c, ()))   # PEANUTS: every call of the constructor (DRAGON BALL: Sparking! ZERO calls it more than once, #290)
    if not calls or b.get(c): return None, None, None, f'[RED] FMallocBinned3 constructor at {c:#x}: {len(calls)} calls and {len(b.get(c, []))} jumps'
    called = ', '.join(f'{a:#x}' for a in calls)
    return calls, vt, slot, f'FMallocBinned3 ({LAYOUTS[slot]}): its constructor at {c:#x}, called at {called}; its vtable {vt:#x}, the name getter slot {slot}'

if __name__ == '__main__':
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import nso
    for path in sys.argv[1:]:
        try: m = nso.read(path)
        except nso.Error as e: print(f'{path}\t-\t{e}'); continue
        call, vt, slot, why = find(bytes(m.image), m.text_end, m.segments[1][0], m.segments[2][0])
        print(f'{path}\t{m.build_id[:16].hex()}\t{why}')


# The thread-local storage allocator pair nninitStartup hands nn::os::SetMemoryAllocatorForThreadLocal. Unreal Engine 5.8.1 (Professor Layton and the New World of Steam, main
# cfeb7d84) gives it two functions that call FMallocBinned3's own allocate and free on the object of the constructor call cut above (main+0x21c520 / +0x21c550: adrp + add x0 of the
# object, then b into the allocator), not through its vtable; the SDK calls the first at once, on pools the cut constructor never built. Unreal Engine 4.26 / 4.27 (RAIN CODE,
# No More Heroes 3, Europa, One Piece Odyssey) give a pair over another allocator and Unreal Engine 5 (OCTOPATH TRAVELER 0) one through the vtable: neither makes the object's address,
# so neither is named. The host gives the SDK its own zone's pair for the named one only (hle_uemalloc.c)
TLS_SETTER = '_ZN2nn2os32SetMemoryAllocatorForThreadLocalEPFPvmmEPFvS1_mE'

def add_imm(w):   # add Xd, Xn, #imm (64-bit, optionally shifted by 12): (d, n, imm), or None
    if (w & 0xFF800000) != 0x91000000: return None
    return w & 31, (w >> 5) & 31, ((w >> 10) & 0xFFF) << (12 * ((w >> 22) & 1))

def _adr(w, pc):   # adr Xd, label: (d, address), or None
    if (w & 0x9F000000) != 0x10000000: return None
    imm = ((w >> 5) & 0x7FFFF) << 2 | (w >> 29) & 3
    if imm & (1 << 20): imm -= 1 << 21
    return w & 31, pc + imm

def _made(word, reg, lo, hi):
    """The address register reg holds at hi from adr, or adrp + add, between lo and hi (the last one written wins); None when it is not made so"""
    val = {}
    for t in range(max(0, lo), hi, 4):
        w = word(t)
        if (a := _adr(w, t)): val[a[0]] = a[1]; continue
        if is_adrp(w): val[w & 31] = adrp_page(w, t); continue
        if (ad := add_imm(w)) and ad[1] in val: val[ad[0]] = val[ad[1]] + ad[2]; continue
        if (w & 31) in val and (w & 0x1F000000) not in (0x14000000,): val.pop(w & 31, None)   # anything else that may write a register forgets it
    return val.get(reg)

def tls_pair(img, text_end, calls):
    """(alloc, free): the callbacks of the one nn::os::SetMemoryAllocatorForThreadLocal call within 0x100 bytes after a cut constructor call whose both functions make that
    call's object in x0 before their first branch; None otherwise"""
    import ue_region
    stubs = ue_region.plt_stubs(img, text_end, TLS_SETTER)
    if not stubs: return None
    word = lambda a: struct.unpack_from('<I', img, a)[0]
    def first_branch(cb):
        for t in range(cb, min(text_end, cb + 48), 4):
            if (word(t) & 0x7C000000) == 0x14000000 or word(t) == RET: return t
        return None
    found = set()
    for c in calls:
        obj = _made(word, 0, c - 16, c)
        if obj is None: continue
        for t in range(c + 4, min(text_end, c + 0x100), 4):
            w = word(t)
            if (w & 0x7C000000) != 0x14000000: continue
            off = w & 0x3FFFFFF; off = off - 0x4000000 if off & 0x2000000 else off
            if t + 4 * off not in stubs: continue
            pair = _made(word, 0, t - 64, t), _made(word, 1, t - 64, t)
            if None not in pair and all((b := first_branch(cb)) and _made(word, 0, cb, b) == obj for cb in pair): found.add(pair)
            break
    return found.pop() if len(found) == 1 else None


# What the cut constructor would have published. Unreal Engine 5.8.1's FMallocBinned3 constructor (Professor Layton and the New World of Steam, main cfeb7d84, +0x8eaf0) ends by
# storing this into GMalloc (+0x8ef70: str x19, [GMalloc]) and GMalloc's address into the variable a GOT slot names (+0x8ef80, GFixedMallocLocationPtr); nothing else sets GMalloc,
# so with the call cut FMemory::Malloc found it null (main+0x1b2fb0). Earlier engines set GMalloc in GCreateMalloc instead, and their constructors store this nowhere: nothing is named.
# The host makes both stores at the allocator gate (hle_uemalloc.c), with the object the gate sees
def _str64(w):   # str Xt, [Xn, #imm] (64-bit, unsigned offset): (t, n, byte offset), or None
    if (w & 0xFFC00000) != 0xF9000000: return None
    return w & 31, (w >> 5) & 31, ((w >> 10) & 0xFFF) * 8

def _ldr64(w):   # ldr Xt, [Xn, #imm] (64-bit, unsigned offset): (t, n, byte offset), or None
    if (w & 0xFFC00000) != 0xF9400000: return None
    return w & 31, (w >> 5) & 31, ((w >> 10) & 0xFFF) * 8

def self_stores(img, text_end, calls):
    """(GMalloc, GOT slot): the one global the constructor of the cut calls stores this in, when it also stores that global's address in the variable a GOT slot names;
    (0, 0) otherwise"""
    if not calls: return 0, 0
    word = lambda a: struct.unpack_from('<I', img, a)[0]
    w = word(calls[0]); off = w & 0x3FFFFFF; off = off - 0x4000000 if off & 0x2000000 else off
    ctor = calls[0] + 4 * off
    this, page, addr, got, glob, slot = {0}, {}, {}, {}, set(), set()
    for t in range(ctor, min(text_end, ctor + 0x2000), 4):
        u = word(t)
        if u == RET: break
        if (u & 0xFC000000) == 0x94000000 or (u & 0xFFFFFC1F) == 0xD63F0000:   # bl, blr: the argument and scratch registers are gone
            this -= set(range(19)); [d.pop(r, None) for d in (page, addr, got) for r in range(19)]; continue
        if (u & 0xFFE0FFE0) == 0xAA0003E0:   # mov xD, xS
            d, src = u & 31, (u >> 16) & 31
            if src in this: this.add(d)
            else: this.discard(d)
            continue
        if is_adrp(u): page[u & 31] = adrp_page(u, t); this.discard(u & 31); continue
        if (a := add_imm(u)):
            if a[1] in page: addr[a[0]] = page[a[1]] + a[2]
            if a[0] != a[1] or a[0] not in addr: this.discard(a[0])
            continue
        if (l := _ldr64(u)):
            if l[1] in page: got[l[0]] = page[l[1]] + l[2]
            this.discard(l[0]); continue
        if (st := _str64(u)):
            if st[0] in this and st[1] in page: glob.add(page[st[1]] + st[2])
            elif st[2] == 0 and st[1] in got and st[0] in addr: slot.add((got[st[1]], addr[st[0]]))
    # GMalloc is the global whose address the constructor also publishes through a GOT slot. Earlier engines' constructors store this in a static of their own (RAIN CODE, No More
    # Heroes 3, Europa, One Piece Odyssey, OCTOPATH TRAVELER 0) and publish nothing: their GMalloc comes from GCreateMalloc, so nothing is named for them
    for g in glob:
        s = [k for k, v in slot if v == g]
        if len(s) == 1 and len(glob) == 1: return g, s[0]
    return 0, 0
