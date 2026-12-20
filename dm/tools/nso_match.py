"""Conservative function matching for opt-in patches across game updates.

Fingerprints cover an entire unwind function, its internal branches, constants and
registers, and the bodies (or imported names) of its direct callees. Only relocation
addresses are normalized. This is code identity evidence, not proof that an updated
game still needs a workaround; enrolling a patch requires checking that assumption.
A rule covers one function ({name, size, fingerprints, cuts}) or several that must change
together ({name, functions: [{size, fingerprints, cuts}, ...]}): a multi-function rule
applies only when every one of its functions matches, never in part.
No fuzzy matching, raw byte scanning or guessed function boundaries.
"""
import hashlib
import json
import struct

from nso_code import fde_ranges


class MatchError(ValueError):
    pass


def _signed(n, bits):
    return n - (1 << bits) if n & (1 << (bits - 1)) else n


def _relative(w):
    """(immediate-bit mask, signed byte displacement) for direct branches."""
    if w & 0x7c000000 == 0x14000000: return 0x03ffffff, _signed(w & 0x3ffffff, 26) * 4
    if w & 0xff000010 == 0x54000000 or w & 0x7e000000 == 0x34000000:
        return 0x00ffffe0, _signed((w >> 5) & 0x7ffff, 19) * 4
    if w & 0x7e000000 == 0x36000000: return 0x0007ffe0, _signed((w >> 5) & 0x3fff, 14) * 4
    return None


def _pc_relative(w):
    return _relative(w) or w & 0x1f000000 == 0x10000000 or w & 0x3b000000 == 0x18000000


class Image:
    def __init__(self, image, text_end):
        from capstone import Cs, CS_ARCH_ARM64, CS_MODE_ARM
        self.image, self.text_end = image, text_end
        self.md = Cs(CS_ARCH_ARM64, CS_MODE_ARM); self.md.detail = True
        self.bodies, self.fingerprints = {}, {}
        try:
            ranges = fde_ranges(image)
        except (AssertionError, ValueError, IndexError, struct.error) as e:
            raise MatchError(f'cannot read function boundaries: {e}') from e
        self.functions = {}
        for start, end in ranges:
            if not 0 <= start < end <= min(text_end, len(image)) or start % 4 or end % 4: continue
            if start in self.functions and self.functions[start] != end:
                raise MatchError(f'conflicting function boundaries at {start:#x}')
            self.functions[start] = end
        self.imports = None

    def _body(self, start):
        if start in self.bodies: return self.bodies[start]
        end = self.functions[start]
        code = self.image[start:end]
        ins = list(self.md.disasm(code, start))
        if len(ins) * 4 != len(code): raise MatchError(f'undecodable function at {start:#x}')
        words = list(struct.unpack('<' + 'I' * len(ins), code))
        normalized, branches = words.copy(), []
        for i, (w, op) in enumerate(zip(words, ins)):
            branch = _relative(w)
            if branch:
                mask, delta = branch; target = op.address + delta
                if not start <= target < end:
                    normalized[i] &= ~mask
                    branches.append((i * 4, target))
            elif w & 0x1f000000 == 0x10000000:  # ADR / ADRP
                delta = _signed(((w >> 29) & 3) | ((w >> 5) & 0x7ffff) << 2, 21)
                if w & 0x80000000 or not start <= op.address + delta < end:
                    normalized[i] &= 0x9f00001f
            elif w & 0x3b000000 == 0x18000000:  # literal load
                target = op.address + _signed((w >> 5) & 0x7ffff, 19) * 4
                if not start <= target < end: normalized[i] &= 0xff00001f
            if w & 0x9f000000 != 0x90000000: continue
            rd = w & 31
            for j in range(i + 1, min(i + 9, len(words))):
                u = words[j]
                # The low part of an ADRP address, not an ordinary member offset.
                if ((u & 0xffc00000 == 0x91000000 or u & 0x3b000000 == 0x39000000)
                        and (u >> 5) & 31 == rd):
                    normalized[j] &= ~0x3ffc00
                    break
                if _relative(u) or ins[j].mnemonic in ('br', 'blr', 'ret'): break
                _, writes = ins[j].regs_access()
                if any(ins[j].reg_name(r) in (f'x{rd}', f'w{rd}', {29: 'fp', 30: 'lr'}.get(rd, '')) for r in writes): break
        digest = hashlib.sha256(struct.pack('<' + 'I' * len(normalized), *normalized)).hexdigest()
        self.bodies[start] = digest, branches
        return digest, branches

    def _import_slots(self):
        """GOT slot -> symbol name from DT_JMPREL; unknown formats cannot match."""
        if self.imports is not None: return self.imports
        self.imports = {}
        img = self.image
        try:
            mod = struct.unpack_from('<I', img, 4)[0]
            dyn = mod + struct.unpack_from('<i', img, mod + 4)[0]
            tags = {}
            for pos in range(dyn, min(len(img) - 15, dyn + 4096 * 16), 16):
                tag, value = struct.unpack_from('<qQ', img, pos)
                if tag == 0: break
                tags[tag] = value
            if tags.get(20) != 7: return self.imports  # DT_PLTREL must be DT_RELA
            for pos in range(tags[23], tags[23] + tags[2], 24):
                slot, info, _ = struct.unpack_from('<QQq', img, pos)
                if info & 0xffffffff != 1026: continue  # R_AARCH64_JUMP_SLOT
                name = struct.unpack_from('<I', img, tags[6] + (info >> 32) * 24)[0] + tags[5]
                self.imports[slot] = bytes(img[name:img.index(0, name)]).decode('utf-8')
        except (KeyError, ValueError, IndexError, struct.error):
            self.imports = {}
        return self.imports

    def _callee(self, target):
        # AArch64 PLT: adrp x16, page; ldr x17,[x16,#lo]; add x16,x16,#lo; br x17.
        if 0 <= target <= min(self.text_end, len(self.image)) - 16:
            a, b, c, d = struct.unpack_from('<4I', self.image, target)
            if (a & 0x9f00001f == 0x90000010 and b & 0xffc003ff == 0xf9400211
                    and c & 0xffc003ff == 0x91000210 and d == 0xd61f0220):
                page = (target & ~0xfff) + (_signed(((a >> 29) & 3) | ((a >> 5) & 0x7ffff) << 2, 21) << 12)
                lo = ((b >> 10) & 0xfff) * 8
                if (c >> 10) & 0xfff == lo:
                    name = self._import_slots().get(page + lo)
                    if name: return ('import', name)
            # The SDK's system call wrappers are assembly without unwind entries; `svc #n; ret` is identified by its call number
            if a & 0xffe0001f == 0xd4000001 and b == 0xd65f03c0 and target not in self.functions: return ('svc', (a >> 5) & 0xffff)
        if target not in self.functions: raise MatchError(f'callee has no verified boundary or import at {target:#x}')
        return ('function', self.functions[target] - target, self._body(target)[0])

    def fingerprint(self, start):
        if start not in self.fingerprints:
            body, branches = self._body(start)
            refs = [(off, self._callee(target)) for off, target in branches]
            self.fingerprints[start] = hashlib.sha256(json.dumps([body, refs], separators=(',', ':')).encode()).hexdigest()
        return self.fingerprints[start]

    def recipe(self, offset, old, new, name):
        """Prepare a rule from a reviewed cut; the caller must validate another build."""
        starts = [s for s, e in self.functions.items() if s <= offset and offset + len(bytes.fromhex(old)) <= e]
        if len(starts) != 1: raise MatchError('cut must belong to exactly one complete unwind function')
        start, = starts
        rule = dict(name=name, size=self.functions[start] - start, fingerprints=[self.fingerprint(start)],
                    cuts=[(offset - start, old, new, name)])
        validate(rule)
        if self.image[offset:offset + len(bytes.fromhex(old))] != bytes.fromhex(old): raise MatchError('original bytes do not match')
        self.match(rule)  # an authoring tool must reject an ambiguous reference too
        return rule

    def patch_recipe(self, cuts, name) -> dict:
        """One rule from several reviewed cuts that must apply together (a constant spread over several functions); the caller must validate another build"""
        functions = {}
        for offset, old, new, reason in cuts:
            starts = [s for s, e in self.functions.items() if s <= offset and offset + len(bytes.fromhex(old)) <= e]
            if len(starts) != 1: raise MatchError(f'cut at {offset:#x} must belong to exactly one complete unwind function')
            if self.image[offset:offset + len(bytes.fromhex(old))] != bytes.fromhex(old): raise MatchError(f'original bytes do not match at {offset:#x}')
            functions.setdefault(starts[0], []).append((offset - starts[0], old, new, reason))
        fns = [dict(size=self.functions[s] - s, fingerprints=[self.fingerprint(s)], cuts=c) for s, c in sorted(functions.items())]
        rule = dict(name=name, **fns[0]) if len(fns) == 1 else dict(name=name, functions=fns)
        validate(rule)
        self.match_patch(rule)
        return rule

    def match(self, rule):
        validate(rule)
        matches = []
        for start, end in self.functions.items():
            if end - start != rule['size']: continue
            try: digest = self.fingerprint(start)
            except MatchError: continue
            if digest in rule['fingerprints']: matches.append(start)
        if len(matches) != 1: raise MatchError(f'{len(matches)} matching functions (need exactly one)')
        start, = matches
        cuts = []
        for delta, old, new, reason in rule['cuts']:
            off = start + delta
            if self.image[off:off + len(bytes.fromhex(old))] != bytes.fromhex(old): raise MatchError(f'original bytes differ at {off:#x}')
            cuts.append((off, old, new, reason + ' [function match]'))
        return cuts

    def match_patch(self, rule):
        """The cuts of a rule of one or several functions: every function must match exactly once, at distinct places, or there are none.
        A miss names every function that did not match (the ones a port to the build must review)"""
        validate(rule)
        if 'functions' not in rule: return self.match(rule)
        cuts, starts, misses, n = [], set(), [], len(rule['functions'])
        for i, fn in enumerate(rule['functions'], 1):
            try: got = self.match(dict(fn, name=rule['name']))
            except MatchError as e:
                misses.append(f'function {i} of {n} ({fn["size"]} bytes): {e}'); continue
            start = got[0][0] - fn['cuts'][0][0]
            if start in starts: misses.append(f'function {i} of {n} matched a function another one did')
            starts.add(start); cuts += got
        if misses: raise MatchError('; '.join(misses) + (f'; the other {n - len(misses)} matched' if len(misses) < n else ''))
        return cuts


def validate(rule):
    """Reject malformed rules and replacements whose meaning depends on an address."""
    if 'functions' in rule:
        if set(rule) != {'name', 'functions'}: raise ValueError('a patch of several functions needs only name and functions')
        if not isinstance(rule['functions'], (list, tuple)) or len(rule['functions']) < 2: raise ValueError('a patch of several functions needs at least two')
        for fn in rule['functions']:
            if 'name' in fn or 'functions' in fn: raise ValueError('a function of a patch has size, fingerprints and cuts only')
            validate(dict(fn, name=rule['name']))
        return
    if set(rule) != {'name', 'size', 'fingerprints', 'cuts'}: raise ValueError('function patch needs name, size, fingerprints and cuts')
    if not rule['name'] or not isinstance(rule['size'], int) or rule['size'] <= 0 or rule['size'] % 4: raise ValueError('invalid function size/name')
    if not isinstance(rule['fingerprints'], (list, tuple)) or not rule['fingerprints']: raise ValueError('missing function fingerprints')
    for digest in rule['fingerprints']:
        if len(digest) != 64 or any(c not in '0123456789abcdef' for c in digest): raise ValueError('invalid function fingerprint')
    if not rule['cuts']: raise ValueError('function patch has no cuts')
    used = set()
    for delta, old, new, reason in rule['cuts']:
        ob, nb = bytes.fromhex(old), bytes.fromhex(new)
        if (not reason or len(ob) != len(nb) or not ob or len(ob) % 4 or delta % 4
                or not 0 <= delta <= rule['size'] - len(ob)): raise ValueError('invalid function-relative cut')
        span = set(range(delta, delta + len(ob)))
        if used & span: raise ValueError('overlapping cuts')
        used |= span
        if any(_pc_relative(w) for w, in struct.iter_unpack('<I', nb)): raise ValueError('replacement must not contain PC-relative instructions')


def resolve(image, text_end, rules, report=print, outcomes=None, red=True):
    """Return verified cuts without mutating the image; refuse missing/ambiguous rules. outcomes, a list, gets (patch name, cut offsets or None, why) for each patch.
    red=False logs a patch that does not apply as a plain line (SDK-wide patches, which a module may not need)"""
    if not rules: return []
    groups = {}
    # Rules with the same name are one patch's reviewed implementations (code another build changed, with its own size or cut offsets): exactly one of them must match
    for rule in rules: groups.setdefault(rule['name'], []).append(rule)
    def missed(name, why):
        report(f'{"[RED] " if red else ""}function patch {name!r} skipped: {why}')
        if outcomes is not None: outcomes.append((name, None, why))
    try: module = Image(image, text_end)
    except MatchError as e:
        for name in groups: missed(name, str(e))
        return []
    cuts = []
    for name, alternatives in groups.items():
        found, misses = [], []
        for i, rule in enumerate(alternatives, 1):
            try: found.append((i, module.match_patch(rule)))
            except MatchError as e: misses.append(str(e))
        if len(found) != 1:
            missed(name, f'{len(found)} implementations match (need exactly one)' if found else '; '.join(misses))
            continue
        (i, got), = found
        cuts.extend(got)
        report(f'function patch {name!r}: matched at {", ".join(f"{c[0]:#x}" for c in got)}' + (f' (implementation {i} of {len(alternatives)})' if len(alternatives) > 1 else ''))
        if outcomes is not None: outcomes.append((name, [c[0] for c in got], f'implementation {i} of {len(alternatives)}'))
    occupied = set()
    for off, old, _, _ in cuts:
        span = set(range(off, off + len(bytes.fromhex(old))))
        if span & occupied: raise MatchError('function patches overlap')
        occupied |= span
    return cuts


# ---- A game's patch tables as data: dm/games/<id>/patches.tsv (dm/games/README.md "patches.tsv"), read by patch_nso.py load_patches beside the profile's patches.py,
# which keeps only code. The rows give exactly the tables a patches.py would define (CUTS, OBS, CAPABILITIES, VARIANT_CUTS, MATCH_CUTS, FRAME_STEP, BINDING; RULES and RULE_COUNTS only here), with
# the same types; anything else is refused, never guessed: an unknown row, a wrong cell count, a build ID the profile's game.tsv (in the same folder) does not
# list for a module other than sdk, a malformed hex or offset, a repeated row. A variant's cuts may come from a rows file beside the table (variant_rows, pinned by
# its SHA-256: cut_rows reads it); a main's frame step stubs are step_* rows, which frame_step_program runs through the same ctx a patches.py FRAME_STEP gets, code
# written for other addresses (a community mod's helpers, pinned the same way: reloc_rows reads them) moved by nso_asm.py relocate
PATCH_TABLE = 'patches.tsv'
PATCH_TABLE_FORMAT = '1'
TABLE_KINDS = ('CUTS', 'OBS', 'CAPABILITIES', 'VARIANT_CUTS', 'MATCH_CUTS', 'FRAME_STEP', 'BINDING', 'RULES', 'RULE_COUNTS')
PATCH_RULES = ('unity_tsb', 'ue3_task_ring', 'ue3_gmalloc')   # the rewriter's rules a profile may name with a `rule` row (patch_nso.py: unity_tsb_sites, ue3_ring_sites, ue3_gmalloc_sites)
BINDING_KEYS = ('what', 'now', 'goal', 'purpose', 'why', 'blocked', 'kept', 'checked')


class TableError(ValueError):
    pass


def profile_builds(game_tsv):
    """{build ID: module name} of a game.tsv's build rows (build <version> <display> <module>=<build ID>...) and nro_build rows (nro_build <version> <NRO>=<build ID>...)"""
    out = {}
    for line in game_tsv.splitlines():
        if not line.strip() or line.lstrip().startswith('#'): continue
        c = [x.strip() for x in line.split('\t')]
        mods = c[3:] if c[0] == 'build' else c[2:] if c[0] == 'nro_build' else []
        for m in mods:
            if '=' in m:
                name, bid = m.split('=', 1); out.setdefault(bid, name)
    return out


def cut_rows(text, source, where='rows'):
    """[(offset, original hex, new hex, reason)] of a variant's rows file (dm/tools/ips_rows.py writes it): <offset> <original> <new> rows, each group under a
    comment line that is its reason, prefixed with source (`<source>: <comment>`; source alone without one). Offsets 0x and lower-case hex without leading zeros, bytes lower-case hex in
    whole 4-byte words, original and new of one length; LF line ends; blank lines between rows. Raises TableError on anything else"""
    import re
    out, why, seen = [], None, set()
    lines = text.split('\n')
    if lines and lines[-1] == '': lines.pop()
    for n, line in enumerate(lines, 1):
        def bad(m): raise TableError(f'{where}:{n}: {m}')
        if '\r' in line: bad('a carriage return (LF line ends only)')
        if not line.strip(): continue
        if line.startswith('#'): why = line[1:].strip(); continue
        c = line.split('\t')
        if len(c) != 3: bad(f'3 cells (<offset> <original> <new>), not {len(c)}')
        if not re.fullmatch(r'0x[0-9a-f]+', c[0]) or f'{int(c[0], 16):#x}' != c[0]: bad(f'offset {c[0]!r}: 0x and lower-case hex digits, no leading zeros')
        for x in c[1:]:
            if not re.fullmatch(r'(?:[0-9a-f]{8})+', x): bad(f'bytes {x!r}: lower-case hex, whole 4-byte words')
        if len(c[1]) != len(c[2]): bad('original and replacement differ in length')
        o = int(c[0], 16)
        if o in seen: bad(f'offset {c[0]} repeated')
        seen.add(o); out.append((o, c[1], c[2], f'{source}: {why}' if why else source))
    if not out: raise TableError(f'{where}: no rows')
    return out


def reloc_rows(text, where='rows'):
    """[(old address, instruction word)] of a frame step's helper code file (step_reloc_block): <old address> <word> <note> rows in the order they are placed, the
    address where the code was written to run (0x and lower-case hex digits, no leading zeros), the word 8 lower-case hex digits (as step_word), the note its
    assembly; comment lines (#) and blank lines between them; LF line ends. Raises TableError on anything else, and on a block nso_asm.py relocate cannot move
    exactly (reloc_check)"""
    import re
    from nso_asm import RelocError, reloc_check
    out = []
    lines = text.split('\n')
    if lines and lines[-1] == '': lines.pop()
    for n, line in enumerate(lines, 1):
        def bad(m): raise TableError(f'{where}:{n}: {m}')
        if '\r' in line: bad('a carriage return (LF line ends only)')
        if not line.strip() or line.startswith('#'): continue
        c = line.split('\t')
        if len(c) != 3: bad(f'3 cells (<old address> <word> <note>), not {len(c)}')
        if not re.fullmatch(r'0x[0-9a-f]+', c[0]) or f'{int(c[0], 16):#x}' != c[0]: bad(f'address {c[0]!r}: 0x and lower-case hex digits, no leading zeros')
        if not re.fullmatch(r'[0-9a-f]{8}', c[1]): bad(f'word {c[1]!r}: one instruction, 8 lower-case hex digits')
        if not c[2].strip(): bad('no note')
        out.append((int(c[0], 16), int(c[1], 16)))
    if not out: raise TableError(f'{where}: no rows')
    try: reloc_check(out)
    except RelocError as e: raise TableError(f'{where}: {e}') from None
    return out


SITE_STUB = 'frame step (0 = original): '   # the reason of a step_reloc_site put starts so


def reloc_program_check(ops, blocks):
    """Refuses (TableError) step_reloc_* rows that would not move exactly, given each step_reloc_block's words (blocks, in row order): two blocks with an old address
    in common, an alias of an address a block has or one repeated, a step_reloc_site at an address code moved from, a site word or original relocate refuses"""
    from nso_asm import RelocError, reloc_class
    moved = {}
    for words in blocks:
        for old, _ in words:
            if old in moved: raise TableError(f'step_reloc_block: {old:#x} is in two blocks')
            moved[old] = 'block'
    for op in ops:
        if op[0] == 'reloc_alias':
            if op[1] in moved: raise TableError(f'step_reloc_alias {op[1]:#x}: ' + ('repeated' if moved[op[1]] == 'alias' else 'an address of a block\'s code'))
            moved[op[1]] = 'alias'
    for op in ops:
        if op[0] != 'reloc_site': continue
        if op[1] in moved: raise TableError(f'step_reloc_site {op[1]:#x}: code moved from there (a block or an alias)')
        try: reloc_class(op[2]); reloc_class(op[3])
        except RelocError as e: raise TableError(f'step_reloc_site {op[1]:#x}: {e}') from None


def frame_step_program(ops, blocks=None):
    """A FRAME_STEP function (ctx) from a main's step_* rows (read_patch_table): each row one call of the ctx a patches.py frame step gets (patch_nso.py "Frame step in
    whole vsyncs"): site → ctx.site, label → the patch area's position (ctx.here()), word → ctx.emit, adrp → ctx.emit(ADRP to the state page or a module offset),
    b / bl → ctx.emit(B / BL to a module offset or a label), put → ctx.put (b:<label> items a branch from that word to the label), render_scale → ctx.render_scale = 1.
    Moved code (nso_asm.py relocate): reloc_block → its words relocated from where they were written to the patch area here; reloc_alias → an address of that code
    that is a label instead (code of the frame step itself); reloc_site → ctx.site, a stub that runs the site's new word when the frame step is on (state +0, the
    target fps, not 0) and its original word when it is off, both relocated, x16, x17 and the flags kept, then ctx.put of a branch to the stub. Every row's size is
    known before any address (nso_asm.py reloc_width), so the moved code's map (each old address → its new one) is complete before the first word: a branch may
    go to code placed later. blocks: a function giving each reloc_block's words, in row order (raises when a file is missing)"""
    from nso_asm import ADRP, B, STP_PRE, LDP_POST, relocate, reloc_layout, reloc_width
    ops = tuple(ops)
    has_reloc = any(op[0].startswith('reloc_') for op in ops)

    def frame_step(ctx):
        at, moved, static, starts = {}, {}, {}, []
        if has_reloc:   # where each label and block will be, from the rows' sizes; then the map of the moved code
            words = blocks(); pos = ctx.here(); wi = iter(words)
            for op in ops:
                k = op[0]
                if k == 'label': static[op[1]] = pos
                elif k in ('word', 'adrp', 'b', 'bl'): pos += 4
                elif k == 'reloc_block':
                    ws = next(wi); starts.append(pos); moved.update(reloc_layout(ws, pos)); pos += 4 * sum(reloc_width(w) for _, w in ws)
                elif k == 'reloc_site': pos += 4 * (8 + reloc_width(op[2]) + reloc_width(op[3]))
            for op in ops:
                if op[0] == 'reloc_alias': moved[op[1]] = static[op[2]]
            wi = iter(words); si = iter(starts)
        for op in ops:
            k = op[0]
            if k == 'site': ctx.site(op[1], op[2])
            elif k == 'label':
                at[op[1]] = ctx.here()
                if has_reloc: assert at[op[1]] == static[op[1]], f'frame step label {op[1]}: at {at[op[1]]:#x}, not {static[op[1]]:#x}'
            elif k == 'word': ctx.emit(op[1])
            elif k == 'adrp': ctx.emit(ADRP(op[1], ctx.here(), ctx.state if op[2] is None else op[2]))
            elif k in ('b', 'bl'): ctx.emit(B(ctx.here(), at[op[1]] if isinstance(op[1], str) else op[1]) | (0x80000000 if k == 'bl' else 0))
            elif k == 'put': ctx.put(op[1], [B(op[1] + 4 * i, at[x]) if isinstance(x, str) else x for i, x in enumerate(op[2])], op[3])
            elif k == 'render_scale': ctx.render_scale = 1
            elif k == 'native_render_scale': ctx.render_scale = 2
            elif k == 'fixed_render_scale': ctx.render_scale = 3
            elif k == 'reloc_block':
                ws = next(wi); start = next(si)
                assert ctx.here() == start, f'frame step block: at {ctx.here():#x}, not {start:#x}'
                for old, w in ws:
                    assert ctx.here() == moved[old]
                    for x in relocate(w, old, ctx.here(), moved): ctx.emit(x)
            elif k == 'reloc_alias': pass
            elif k == 'reloc_site':
                off, orig, w, why = op[1:]
                ctx.site(off, struct.pack('<I', orig).hex())
                start = ctx.here()
                # cbz changes no flags: every original flag and scratch register is kept, also at a site whose caller reads the flags it leaves
                for x in (STP_PRE(16, 17, 31, -16), ADRP(16, start + 4, ctx.state), 0xb9400210, 0x34000010 | ((3 + reloc_width(w)) << 5), LDP_POST(16, 17, 31, 16)):
                    ctx.emit(x)   # stp x16,x17,[sp,#-16]!; adrp x16,state; ldr w16,[x16]; cbz w16,original; ldp x16,x17,[sp],#16
                for x in relocate(w, off, ctx.here(), moved): ctx.emit(x)
                ctx.emit(B(ctx.here(), off + 4)); ctx.emit(LDP_POST(16, 17, 31, 16))
                for x in relocate(orig, off, ctx.here()): ctx.emit(x)
                ctx.emit(B(ctx.here(), off + 4))
                ctx.put(off, [B(off, start)], SITE_STUB + why)
            else: raise AssertionError(op)
    frame_step.ops = ops   # the program, for docs and tests
    # whether the stubs read the frame step state page (an adrp of it, a render-scale stub, a step_reloc_site's on/off test): only then does the rewriter reserve
    # the page and name it to the host (patch_nso.py "Frame step in whole vsyncs"); rows that never read it are stubs without a frame clock, written through the
    # same byte-checked sites and patch area (a build-gated code fix that does not fit at its site)
    frame_step.reads_state = any(op[0] in ('render_scale', 'reloc_site') or (op[0] == 'adrp' and op[2] is None) for op in ops)
    return frame_step


def read_patch_table(path, builds=None, modules=None):
    """The tables of a patches.tsv: {kind: table} for each kind it has rows of, as a patches.py defines them. builds: {build ID: module} the rows may name (default:
    profile_builds of game.tsv beside the file); modules: the module names MATCH_CUTS may name (default: game.tsv's modules row). Raises TableError"""
    import os, re
    here = os.path.dirname(os.path.abspath(path))
    if builds is None or modules is None:
        gt = os.path.join(here, 'game.tsv')
        if not os.path.isfile(gt): raise TableError(f'{path}: no game.tsv beside it (its rows name the builds of that profile)')
        with open(gt, encoding='utf-8') as f: text = f.read()
        if builds is None: builds = profile_builds(text)
        if modules is None:
            rows = [[x.strip() for x in l.split('\t')] for l in text.splitlines() if l.strip() and not l.lstrip().startswith('#')]
            modules = next((r[1].split() for r in rows if r[0] == 'modules' and len(r) > 1), [])
    with open(path, 'rb') as f: raw = f.read()
    try: text = raw.decode('utf-8')
    except UnicodeDecodeError as e: raise TableError(f'{path}: not UTF-8 ({e})') from e
    hexw = re.compile(r'[0-9a-f]+')
    tables, seen, rule, fn = {}, set(), None, None
    steps, files = {}, {}   # {build ID: step program state}; {variant: [variant_rows / variant_pin rows]}

    def bad(n, why): raise TableError(f'{path}:{n}: {why}')
    def off(n, s, what='offset'):
        if not re.fullmatch(r'0x[0-9a-f]+', s) or f'{int(s, 16):#x}' != s: bad(n, f'{what} {s!r}: 0x and lower-case hex digits, no leading zeros')
        return int(s, 16)
    def words(n, s, what):
        if not hexw.fullmatch(s) or len(s) % 8: bad(n, f'{what} {s!r}: lower-case hex, whole 4-byte words')
        return s
    def reason(n, s):
        if not s.strip(): bad(n, 'no reason')
        return s
    def build(n, s):
        if not re.fullmatch(r'[0-9a-f]{32}', s): bad(n, f'build ID {s!r}: 32 lower-case hex digits (the first 16 bytes of the module\'s)')
        if s not in builds: bad(n, f'build {s} is no build or nro_build of this profile\'s game.tsv')
        if builds[s] == 'sdk': bad(n, f'build {s} is an sdk build: its patches go in dm/tools/sdk_patches.py, for every game')
        return s
    def once(n, key):
        if key in seen: bad(n, f'{key[0]} row repeated: {key[1:]}')
        seen.add(key)
    def cut(n, c):
        o, ob, nb = off(n, c[0]), words(n, c[1], 'original'), words(n, c[2], 'replacement')
        if len(ob) != len(nb): bad(n, 'original and replacement differ in length')
        return (o, ob, nb, reason(n, c[3]))
    def close_rule(n):
        if rule is None: return
        try: validate(rule[1])
        except ValueError as e: bad(n, f'MATCH_CUTS {rule[1]["name"]!r}: {e}')

    lines = text.split('\n')
    if lines and lines[-1] == '': lines.pop()
    fmt = False
    for n, line in enumerate(lines, 1):
        if '\r' in line: bad(n, 'a carriage return (LF line ends only)')
        if not line.strip() or line.startswith('#'): continue
        k, *c = line.split('\t')
        if not fmt:
            if [k] + c != ['format', PATCH_TABLE_FORMAT]: bad(n, f'the first row must be format<TAB>{PATCH_TABLE_FORMAT}')
            fmt = True; continue
        want = {'cut': 5, 'obs': 5, 'capability': 2, 'variant_cut': 6, 'match': (2, 4), 'match_function': 2, 'match_cut': 4, 'variant_rows': 5, 'variant_pin': 3,
                'step_site': 3, 'step_label': 2, 'step_word': 3, 'step_adrp': 4, 'step_b': 3, 'step_put': 4, 'step_render_scale': 1,
                'step_native_render_scale': 1,
                'step_fixed_render_scale': 1,
                'step_bl': 3, 'step_reloc_block': 4, 'step_reloc_alias': 3, 'step_reloc_site': 5, 'rule': (2, 3)}
        if k == 'binding':
            if not c: bad(n, 'binding without fields')
            e = {}
            for x in c:
                if '=' not in x: bad(n, f'binding field {x!r}: <key>=<text>')
                key, v = x.split('=', 1)
                if key not in BINDING_KEYS: bad(n, f'binding key {key!r}: one of {", ".join(BINDING_KEYS)}')
                if key in e: bad(n, f'binding key {key} twice')
                if not v.strip(): bad(n, f'binding {key} is empty')
                e[key] = v
            tables.setdefault('BINDING', []).append(e); continue
        if k not in want: bad(n, f'unknown row {k!r}')
        if len(c) not in (want[k] if isinstance(want[k], tuple) else (want[k],)): bad(n, f'{k}: {want[k]} cells after the row name, not {len(c)}')
        if k == 'cut':
            b = build(n, c[0]); e = cut(n, c[1:]); once(n, ('cut', b, e[0]))
            tables.setdefault('CUTS', {}).setdefault(b, []).append(e)
        elif k == 'obs':
            b = build(n, c[0]); o = off(n, c[1]); once(n, ('obs', b, o))
            gate = off(n, c[2], 'gate number')
            if not re.fullmatch(r'[0-9a-f]{8}', c[3]): bad(n, f'original instruction {c[3]!r}: one word, 8 lower-case hex digits')
            tables.setdefault('OBS', {}).setdefault(b, []).append((o, gate, c[3], reason(n, c[4])))
        elif k == 'rule':
            if c[0] not in PATCH_RULES: bad(n, f'rule {c[0]!r}: one of {", ".join(PATCH_RULES)}')
            once(n, ('rule', c[0]))
            if len(c) == 3:   # rule <name> <count> <reason>: the loads (sites for ue3_task_ring, setups for ue3_gmalloc) the rule must change in the module it reaches (patch_nso.py unity_tsb_red, ue3_ring_red, ue3_gmalloc_red)
                if not re.fullmatch(r'[1-9][0-9]*', c[1]): bad(n, f'rule {c[0]}: count {c[1]!r}, a whole number from 1, no leading zeros')
                tables.setdefault('RULE_COUNTS', {})[c[0]] = int(c[1])
            tables.setdefault('RULES', {})[c[0]] = reason(n, c[-1])
        elif k == 'capability':
            b = build(n, c[0])
            if not re.fullmatch(r'[A-Z][A-Z0-9_]*', c[1]): bad(n, f'capability {c[1]!r}: upper case, digits, _')
            once(n, ('capability', b, c[1]))
            caps = tables.setdefault('CAPABILITIES', {}); caps[b] = caps.get(b, ()) + (c[1],)
        elif k == 'variant_cut':
            if not re.fullmatch(r'[0-9A-Za-z_]+', c[0]): bad(n, f'variant {c[0]!r}: letters, digits, _')
            b = build(n, c[1]); e = cut(n, c[2:]); once(n, ('variant_cut', c[0], b, e[0]))
            tables.setdefault('VARIANT_CUTS', {}).setdefault(c[0], {}).setdefault(b, []).append(e)
        elif k == 'match':
            close_rule(n)
            if c[0] not in modules: bad(n, f'MATCH_CUTS of module {c[0]!r}, which game.tsv\'s modules row does not list')
            if c[0] == 'sdk': bad(n, 'SDK fixes belong in dm/tools/sdk_patches.py, for every game')
            if not c[1].strip(): bad(n, 'a rule without a name')
            if len(c) == 2: r = {'name': c[1], 'functions': []}; fn = None
            else:
                if not re.fullmatch(r'[1-9][0-9]*', c[2]): bad(n, f'function size {c[2]!r}: a decimal byte count')
                r = {'name': c[1], 'size': int(c[2]), 'fingerprints': c[3].split(','), 'cuts': []}; fn = r
            rule = (c[0], r); tables.setdefault('MATCH_CUTS', {}).setdefault(c[0], []).append(r)
        elif k == 'match_function':
            if rule is None or 'functions' not in rule[1]: bad(n, 'match_function outside a match row of several functions')
            if not re.fullmatch(r'[1-9][0-9]*', c[0]): bad(n, f'function size {c[0]!r}: a decimal byte count')
            fn = {'size': int(c[0]), 'fingerprints': c[1].split(','), 'cuts': []}; rule[1]['functions'].append(fn)
        elif k == 'match_cut':
            if fn is None: bad(n, 'match_cut outside a function (a match row with a size, or a match_function row)')
            fn['cuts'].append(cut(n, c))
        elif k in ('variant_rows', 'variant_pin'):
            if not re.fullmatch(r'[0-9A-Za-z_]+', c[0]): bad(n, f'variant {c[0]!r}: letters, digits, _')
            b = build(n, c[1]) if k == 'variant_rows' else None
            rel, digest = c[-3:-1] if k == 'variant_rows' else c[1:3]
            if not re.fullmatch(r'[0-9A-Za-z_][0-9A-Za-z_.-]*(?:/[0-9A-Za-z_][0-9A-Za-z_.-]*)*', rel) or '..' in rel.split('/'):
                bad(n, f'file {rel!r}: a path inside the profile folder, / between names')
            if not re.fullmatch(r'[0-9a-f]{64}', digest): bad(n, f'SHA-256 {digest!r}: 64 lower-case hex digits')
            once(n, ('variant file', c[0], rel))
            if k == 'variant_rows':
                once(n, ('variant_rows', c[0], b))
                if not c[4].strip(): bad(n, 'no source')
            files.setdefault(c[0], []).append((n, k, b, rel, digest, c[4] if k == 'variant_rows' else None))
        elif k.startswith('step_'):
            b = build(n, c[0])
            if builds[b] != 'main': bad(n, f'{k}: build {b} is a {builds[b]} build (frame step stubs are a main\'s)')
            st = steps.setdefault(b, {'ops': [], 'labels': set(), 'used': set(), 'puts': 0, 'scale': False, 'files': [], 'at': {}})
            def site_at(o, what):   # a step_reloc_site row is a site and a put: no step_site or step_put row at its offset
                if 'both' in st['at'].get(o, ()) or (what == 'both' and o in st['at']): bad(n, f'{k} {o:#x}: a step_reloc_site row and another site or put there')
                st['at'].setdefault(o, set()).add(what)
            def label(s, use=True):
                if not re.fullmatch(r'[a-z][a-z0-9_]*', s): bad(n, f'label {s!r}: lower case, digits, _')
                if use:
                    if s not in st['labels']: bad(n, f'label {s} is not defined above (a branch to a label goes back to it)')
                    st['used'].add(s)
                return s
            def note(s):
                if not s.strip(): bad(n, 'no note')
            if k == 'step_site':
                o = off(n, c[1]); once(n, ('step_site', b, o)); site_at(o, 'site'); st['ops'].append(('site', o, words(n, c[2], 'original')))
            elif k == 'step_label':
                if label(c[1], use=False) in st['labels']: bad(n, f'label {c[1]} defined twice')
                st['labels'].add(c[1]); st['ops'].append(('label', c[1]))
            elif k == 'step_word':
                if not re.fullmatch(r'[0-9a-f]{8}', c[1]): bad(n, f'word {c[1]!r}: one instruction, 8 lower-case hex digits')
                note(c[2]); st['ops'].append(('word', int(c[1], 16)))
            elif k == 'step_adrp':
                m = re.fullmatch(r'x([0-9]|[12][0-9]|30)', c[1])
                if not m: bad(n, f'register {c[1]!r}: x0 to x30')
                note(c[3]); st['ops'].append(('adrp', int(m.group(1)), None if c[2] == 'state' else off(n, c[2], 'target (state or a module offset)')))
            elif k in ('step_b', 'step_bl'):
                note(c[2]); st['ops'].append((k[5:], label(c[1]) if not c[1].startswith('0x') else off(n, c[1], 'target')))
            elif k == 'step_put':
                o = off(n, c[1]); once(n, ('step_put', b, o)); site_at(o, 'put'); items = []
                for x in c[2].split(','):
                    if x.startswith('b:'): items.append(label(x[2:]))
                    elif re.fullmatch(r'[0-9a-f]{8}', x): items.append(int(x, 16))
                    else: bad(n, f'put word {x!r}: b:<label> or 8 lower-case hex digits')
                st['puts'] += 1; st['ops'].append(('put', o, tuple(items), reason(n, c[3])))
            elif k in ('step_render_scale', 'step_native_render_scale', 'step_fixed_render_scale'):
                if st['scale']: bad(n, 'step_render_scale repeated')
                st['scale'] = True; st['ops'].append((k[5:],))
            elif k == 'step_reloc_block':
                rel, digest = c[1], c[2]
                if not re.fullmatch(r'[0-9A-Za-z_][0-9A-Za-z_.-]*(?:/[0-9A-Za-z_][0-9A-Za-z_.-]*)*', rel) or '..' in rel.split('/'):
                    bad(n, f'file {rel!r}: a path inside the profile folder, / between names')
                if not re.fullmatch(r'[0-9a-f]{64}', digest): bad(n, f'SHA-256 {digest!r}: 64 lower-case hex digits')
                if not c[3].strip(): bad(n, 'no source')
                once(n, ('step_reloc_block', b, rel)); st['files'].append((n, rel, digest)); st['ops'].append(('reloc_block',))
            elif k == 'step_reloc_alias':
                st['ops'].append(('reloc_alias', off(n, c[1], 'address'), label(c[2])))
            elif k == 'step_reloc_site':
                o = off(n, c[1]); once(n, ('step_reloc_site', b, o)); site_at(o, 'both')
                if not re.fullmatch(r'[0-9a-f]{8}', c[2]): bad(n, f'original {c[2]!r}: the one instruction there, its 4 bytes as 8 lower-case hex digits')
                if not re.fullmatch(r'[0-9a-f]{8}', c[3]): bad(n, f'word {c[3]!r}: one instruction, 8 lower-case hex digits')
                st['puts'] += 1; st['ops'].append(('reloc_site', o, struct.unpack('<I', bytes.fromhex(c[2]))[0], int(c[3], 16), reason(n, c[4])))
    if not fmt: raise TableError(f'{path}: no rows (a file without tables is left out)')
    close_rule(len(lines))
    for b, st in steps.items():
        if not st['puts']: bad(len(lines), f'the frame step rows of build {b} put nothing (no step_put or step_reloc_site row)')
        if st['labels'] - st['used']: bad(len(lines), f'label(s) {", ".join(sorted(st["labels"] - st["used"]))} of build {b}: never used')
        has_reloc = any(op[0].startswith('reloc_') for op in st['ops'])
        if has_reloc and not st['files']: bad(len(lines), f'step_reloc_alias or step_reloc_site rows of build {b} without a step_reloc_block row')
        # the moved code's files: each checked against its pinned SHA-256 and read when all are here; when one is missing (an APK that does not carry this game's
        # folder) only running the frame step stops, which no rewrite of another game does
        def block_words(fs=tuple(st['files']), ops=tuple(st['ops']), b=b):
            got = []
            for n, rel, digest in fs:
                p = os.path.join(here, *rel.split('/'))
                if not os.path.isfile(p): raise TableError(f'{path}:{n}: {rel} is missing: the frame step of this build cannot be made without it')
                with open(p, 'rb') as f: data = f.read()
                if hashlib.sha256(data).hexdigest() != digest: raise TableError(f'{path}:{n}: {rel}: not the file this row pins (its SHA-256 is {hashlib.sha256(data).hexdigest()})')
                try: got.append(reloc_rows(data.decode('utf-8'), rel))
                except UnicodeDecodeError as e: raise TableError(f'{path}:{n}: {rel}: not UTF-8 ({e})') from None
            try: reloc_program_check(ops, got)
            except TableError as e: raise TableError(f'{path}: build {b}: {e}') from None
            return got
        if has_reloc and all(os.path.isfile(os.path.join(here, *rel.split('/'))) for _, rel, _ in st['files']):
            words = block_words()
            tables.setdefault('FRAME_STEP', {})[b] = frame_step_program(st['ops'], lambda words=words: words)
        else: tables.setdefault('FRAME_STEP', {})[b] = frame_step_program(st['ops'], block_words if has_reloc else None)
    # a variant's rows files: when every file its rows name is here, each is checked against its pinned SHA-256 and its cut rows read; when one is missing (an
    # APK that does not carry this game's folder) the variant is not there, and nothing else stops
    for var, fs in files.items():
        if not any(k == 'variant_rows' for _, k, *_ in fs): bad(fs[0][0], f'variant {var}: variant_pin without a variant_rows row')
        paths = [(x, os.path.join(here, *x[3].split('/'))) for x in fs]
        if not all(os.path.isfile(p) for _, p in paths): continue
        got = {}
        for (n, k, b, rel, digest, source), p in paths:
            with open(p, 'rb') as f: data = f.read()
            if hashlib.sha256(data).hexdigest() != digest: bad(n, f'{rel}: not the file this row pins (its SHA-256 is {hashlib.sha256(data).hexdigest()})')
            if k == 'variant_rows':
                try: got[b] = cut_rows(data.decode('utf-8'), source, rel)
                except UnicodeDecodeError as e: bad(n, f'{rel}: not UTF-8 ({e})')
        vc = tables.setdefault('VARIANT_CUTS', {}).setdefault(var, {})
        for b, rs in got.items():
            if b in vc: bad(len(lines), f'variant {var} of build {b}: variant_cut rows and a variant_rows file (one or the other)')
            vc[b] = rs
    return tables


def load_patch_file(path):
    """The tables of one patch file, patches.tsv (read_patch_table) or a patches.py (run as patch_nso.py runs it, from dm/tools): {table name: value} for each it has"""
    import importlib.util, os, sys
    if os.path.basename(path) == PATCH_TABLE: return read_patch_table(path)
    here = os.path.dirname(os.path.abspath(__file__))
    if here not in sys.path: sys.path.insert(0, here)   # a patch file imports the rewriter's helpers (nso_asm)
    _LOADS.append(path)
    spec = importlib.util.spec_from_file_location(f'patches_file_{len(_LOADS)}', path); m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
    return {k: getattr(m, k) for k in PATCH_KINDS if hasattr(m, k)}


_LOADS = []
PATCH_KINDS = ('CUTS', 'OBS', 'FRAME_STEP', 'CAPABILITIES', 'VARIANT_CUTS', 'MATCH_CUTS', 'BINDING')   # what a patch file may define


def registered_cuts(build_id):
    """The CUTS the patch files register for a build ID (dm/tools/sdk_patches.py, dm/games/*/patches.tsv and patches.py), or None"""
    import glob, os
    here = os.path.dirname(os.path.abspath(__file__))
    for path in [os.path.join(here, 'sdk_patches.py')] + sorted(glob.glob(os.path.join(here, '../games/*/patches.tsv')) + glob.glob(os.path.join(here, '../games/*/patches.py'))):
        cuts = load_patch_file(path).get('CUTS', {})
        if build_id in cuts: return cuts[build_id]
    return None


if __name__ == '__main__':
    import argparse, os
    from nso_syms import load
    ap = argparse.ArgumentParser(description='Prepare an opt-in function patch from a reviewed NSO cut, or from all of a registered build\'s cuts as one patch (--registered); '
                                 'verify its match on another build before registering it.')
    ap.add_argument('nso'); ap.add_argument('cut', nargs='*', metavar='offset old new name', help='one reviewed cut')
    ap.add_argument('--registered', metavar='NAME', help='every cut the patch files register for this NSO\'s build ID, as one patch NAME that applies whole or not at all')
    args = ap.parse_args()
    with open(args.nso, 'rb') as f: header = f.read(0x50)
    module = Image(load(args.nso), struct.unpack_from('<I', header, 0x18)[0])
    if args.registered:
        if args.cut: ap.error('--registered takes no cut')
        bid = header[0x40:0x50].hex()
        cuts = registered_cuts(bid)
        if not cuts: ap.error(f'no CUTS registered for build {bid}')
        where = f'{os.path.basename(args.nso)} {bid[:8]}'
        rule = module.patch_recipe([(off, old, new, f'{why} (as {where} +{off:#x})') for off, old, new, why in cuts], args.registered)
    else:
        if len(args.cut) != 4: ap.error('give offset, old, new and name, or --registered NAME')
        rule = module.recipe(int(args.cut[0], 0), args.cut[1], args.cut[2], args.cut[3])
    print(json.dumps(rule, indent=2))
