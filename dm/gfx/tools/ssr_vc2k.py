# Visual Concepts 2K's archives (NBA 2K26): the 0A index names the archives 0A..3P (concatenated ZIP .iff containers, audio and video streams); the .shader
# members of the ZIPs are records ssr_vc2k_main.record reads (Oodle LZNA through the game's own decoder). jobs claims every archive 0A names, so the multi-GB
# streams (2Y, 3I) are never scanned whole; a targeted run reads the exact #VC2K@ offsets shader_map.tsv records, without the ZIP directories.
# A reader of shader_split.py: shader_readers.py has the contract and the order
import bisect
import collections
import os
import re
import struct

import ssr_vc2k_main

MAGICS = ()
JOB = 'VC2K'   # (JOB, 'scan', ((archive offset, size), ...)) or (JOB, 'direct', ((data offset, stored size, size, method), ...))
IDX_MAGIC = b'\xbf\xb3\x00\xaa\x00\x00\x00\x00'
_MAP_RE = re.compile(r'#VC2K@([0-9a-f]+)\+([0-9a-f]+)\+([0-9a-f]+)\+([0-9]+)$')


def _direct_disabled(ss):
    """PEANUTS: a union shader_map.tsv records shared keys at the first listed version's archive offsets; a targeted split of a later version must scan its 0A ZIP entries instead of seeking to the first version's offsets."""
    versions = ss.GAME.words('shader_versions', '')
    if len(versions) < 2: return False
    mains = [p for p in os.environ.get('DM_SPLIT_MAINS', '').splitlines() if p]
    ver = ss.single_shader_version(mains)
    return bool(ver and ver != versions[0])


def map_entries(ss, files):
    """The #VC2K@ rows of shader_map.tsv: {rel: [(data offset, stored size, size, method), ...]}"""
    rels = {r for _, r in files}
    out = collections.defaultdict(list)
    for s in ss.map_sources():
        r = ss.source_file(s, rels)
        if not r: continue
        m = _MAP_RE.search(s, len(r))
        if m: out[r].append((int(m.group(1), 16), int(m.group(2), 16), int(m.group(3), 16), int(m.group(4))))
    return {r: sorted(set(v)) for r, v in out.items()}


def jobs(ss, files, want=None):
    """(jobs, the paths they claim): 0A holds a 48-byte table of the archives and a 16-byte sorted index of entries over 0A..3P. A full run scans each ZIP
    entry's directory in slices of 2,000; a targeted run (want) reads the recorded offsets in slices of 512"""
    by_rel = {r: p for p, r in files}
    out, taken = [], set()
    direct_map = map_entries(ss, files) if want is not None and not _direct_disabled(ss) else {}
    for p0, r0 in sorted((p, r) for p, r in files if r == '0A' or r.endswith('/0A')):
        with ss.open(p0, 'rb') as f:
            hdr = f.read(0x30)
            if len(hdr) < 0x30 or hdr[:8] != IDX_MAGIC: continue
            _, ver, n_arch, _, n_ent, _ = struct.unpack('<6Q', hdr)
            if ver != 4 or not (0 < n_arch <= 512): continue
            archs, cum = [], 0
            for _ in range(n_arch):
                rec = f.read(48)
                if len(rec) < 48: break
                sz4, _, name_b = struct.unpack('<QQ32s', rec)
                nm = name_b.split(b'\0', 1)[0].decode('ascii', 'ignore')
                archs.append((nm, cum, sz4 * 4)); cum += sz4 * 4
            pfx = r0[:-2]
            root_rels = {pfx + nm for nm, _, _ in archs if (pfx + nm) in by_rel}
            taken |= {by_rel[r] for r in root_rels}
            root_direct = {r: v for r, v in direct_map.items() if r in root_rels}
            if want is not None and root_direct:
                for r in sorted(root_direct):
                    vs = root_direct[r]
                    for i in range(0, len(vs), 512): out.append((by_rel[r], r, (JOB, 'direct', tuple(vs[i:i + 512]))))
                continue
            etbl = f.read(n_ent * 16)
        bases = [b for _, b, _ in archs]
        by_arch = collections.defaultdict(list)
        for off in range(0, len(etbl) - 15, 16):
            _, v = struct.unpack_from('<QQ', etbl, off)
            sz, voff = v & 0x1fffffff, (v >> 29) * 4
            idx = bisect.bisect_right(bases, voff) - 1
            if 0 <= idx < len(archs):
                nm, base, _ = archs[idx]
                by_arch[nm].append((voff - base, sz))
        for nm, _, _ in archs:
            r = pfx + nm
            ents = by_arch.get(nm)
            if r not in by_rel or not ents: continue
            p = by_rel[r]
            if nm != '0A':
                with ss.open(p, 'rb') as af:
                    if af.read(4) != b'PK\x03\x04': continue
            ents.sort()
            for i in range(0, len(ents), 2000): out.append((p, r, (JOB, 'scan', tuple(ents[i:i + 2000]))))
    return out, taken


def _one(ss, f, rel, data_off, csz, usz, method, out):
    label = f'/{rel}#VC2K@{data_off:x}+{csz:x}+{usz:x}+{method}'
    f.seek(data_off); comp = f.read(csz)
    if len(comp) != csz: ss.red(f'{label}: short read ({len(comp)} of {csz})')
    ssr_vc2k_main.record(ss, comp, method, usz, label, out)


def members(ss, path, rel, ents, out):
    """A slice of the ZIP .iff entries: their .shader members, each member name once in the slice, read before any is decoded"""
    seen, todo = set(), []
    with ss.open(path, 'rb') as f:
        for loff, sz in ents:
            if sz < 22: continue
            er = min(sz, 128); f.seek(loff + sz - er); ebuf = f.read(er)
            epos = ebuf.rfind(b'PK\x05\x06')
            if epos == -1 and sz > 128:
                er = min(sz, 65558); f.seek(loff + sz - er); ebuf = f.read(er)
                epos = ebuf.rfind(b'PK\x05\x06')
            if epos == -1 or epos + 22 > len(ebuf): continue
            cd_sz, cd_off = struct.unpack_from('<II', ebuf, epos + 12)
            if not cd_sz or cd_off + cd_sz > sz: continue
            if sz - er <= cd_off: cd = ebuf[cd_off - (sz - er):cd_off - (sz - er) + cd_sz]
            else: f.seek(loff + cd_off); cd = f.read(cd_sz)
            if b'.shader' not in cd: continue
            pos = 0
            while pos + 46 <= len(cd) and cd[pos:pos + 4] == b'PK\x01\x02':
                method = struct.unpack_from('<H', cd, pos + 10)[0]
                csz, usz, nlen, elen, clen = struct.unpack_from('<IIHHH', cd, pos + 20)
                lhoff = struct.unpack_from('<I', cd, pos + 42)[0]
                name = cd[pos + 46:pos + 46 + nlen]
                pos += 46 + nlen + elen + clen
                if name.endswith(b'.shader') and name not in seen:
                    seen.add(name); todo.append((loff, lhoff, csz, usz, method))
        for loff, lhoff, csz, usz, method in todo:
            f.seek(loff + lhoff); lh = f.read(30)
            if len(lh) < 30 or lh[:4] != b'PK\x03\x04': continue
            nlen, elen = struct.unpack_from('<HH', lh, 26)
            _one(ss, f, rel, loff + lhoff + 30 + nlen + elen, csz, usz, method, out)


def direct(ss, path, rel, ents, out):
    """A targeted run: the recorded #VC2K@ records"""
    with ss.open(path, 'rb') as f:
        for data_off, csz, usz, method in ents: _one(ss, f, rel, data_off, csz, usz, method, out)


def scan(ss, path, rel, head, args, found, trees):
    mode, ents = args[2][1], args[2][2]
    (direct if mode == 'direct' else members)(ss, path, rel, ents, found)
    return rel, ss.uniq_keys(found), ss.var_pairs(found), trees
