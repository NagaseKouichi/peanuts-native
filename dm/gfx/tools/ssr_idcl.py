# id Tech 7 IDCL v12 .resources archives (DOOM Eternal: base/gameresources*.resources and level .resources): the NVN GLSLC outputs of their renderProgResource
# entries (jobs, idcl_shaders). A reader of shader_split.py: shader_readers.py has the contract and the order
#
# Header (0x7c bytes, LE): 'IDCL', u32 version (12), ..., +0x20 {u32 nfiles, u32 ndep, u32 ndepidx, u32 nstridx},
# +0x40 a_str, +0x50 a_files (0x7c), +0x58 a_deps, +0x60 a_depidx, +0x68 a_data.
# File table: nfiles x 0x90 bytes; +0x20 u64 si -> type = strs[idx[si]], name = strs[idx[si + 1]]; +0x38 {u64 doff, u64 csz, u64 usz}.
# When csz != usz, the entry is Oodle Kraken compressed. Only 'renderProgResource' entries hold NVN GLSLC outputs.
import struct

IDCL = b'IDCL'
IDCL_HDR_LEN = 0x7c
IDCL_ENT_LEN = 0x90
MAGICS = ()     # an IDCL archive is jobs' only (scan_jobs leaves it out of the plain files), never a file job
JOB = 'IDCL'    # job tag of a range of an IDCL archive's renderProgResource entries (jobs)


def render_progs(ss, path):
    """The archive's renderProgResource entries -> [(name, data_offset, comp_size, uncomp_size)], in index order; None when path is not IDCL v12"""
    with ss.open(path, 'rb') as f:
        hdr = f.read(IDCL_HDR_LEN)
        if len(hdr) < IDCL_HDR_LEN or hdr[:4] != IDCL or struct.unpack_from('<I', hdr, 4)[0] != 12: return None
        nfiles, _, ndepidx, nstridx = struct.unpack_from('<4I', hdr, 0x20)
        a_str = struct.unpack_from('<Q', hdr, 0x40)[0]
        a_files = struct.unpack_from('<Q', hdr, 0x50)[0]
        a_deps = struct.unpack_from('<Q', hdr, 0x58)[0]
        a_depidx = struct.unpack_from('<Q', hdr, 0x60)[0]
        f.seek(0, 2); fsize = f.tell()
        if a_str >= fsize or a_deps > fsize or a_files + nfiles * IDCL_ENT_LEN > fsize:
            raise ValueError('IDCL header table extends past end of archive')
        f.seek(a_str); ns = struct.unpack('<Q', f.read(8))[0]
        offs = struct.unpack(f'<{ns}Q', f.read(8 * ns))
        blob = f.read(a_deps - f.tell())
        strs = [blob[o:blob.index(0, o)].decode('utf-8', 'replace') for o in offs]
        a_sidx = a_depidx + ndepidx * 4
        if a_sidx + nstridx * 8 > fsize: raise ValueError('IDCL string index table extends past end of archive')
        f.seek(a_sidx); idx_arr = struct.unpack(f'<{nstridx}Q', f.read(8 * nstridx))
        f.seek(a_files); ftbl = f.read(nfiles * IDCL_ENT_LEN)
    out = []
    for i in range(nfiles):
        base = i * IDCL_ENT_LEN
        si = struct.unpack_from('<Q', ftbl, base + 0x20)[0]
        if si + 1 >= nstridx: continue
        t_idx, n_idx = idx_arr[si], idx_arr[si + 1]
        if t_idx >= ns or n_idx >= ns or strs[t_idx] != 'renderProgResource': continue
        doff, csz, usz = struct.unpack_from('<3Q', ftbl, base + 0x38)
        if doff + csz > fsize: raise ValueError(f'IDCL entry {strs[n_idx]} extends past end of archive')
        out.append((strs[n_idx], doff, csz, usz))
    return out


def read(f, doff, csz, usz, decode):
    """Read and, when stored compressed, Oodle-decode one IDCL entry"""
    f.seek(doff); raw = f.read(csz)
    if len(raw) != csz: raise ValueError(f'short IDCL read ({len(raw)} of {csz} bytes)')
    return raw if csz == usz else decode(raw, usz)


def jobs(ss, files, parts=64):
    """Every renderProgResource entry of every IDCL v12 .resources archive in ranges of about equal stored length. All IDCL archives (including level archives with no
    renderProgResource entries) are returned in the claimed set so the fallback blob scanner does not read gigabytes of non-shader resources."""
    arcs, claimed = [], set()
    for p, r in files:
        try: es = render_progs(ss, p)
        except OSError: continue
        except (ValueError, struct.error) as e: claimed.add(p); print(f'[RED] /{r}: the IDCL index cannot be read ({e}); skipped', flush=True); continue
        if es is None: continue
        claimed.add(p)
        if es: arcs.append((p, r, es))
    out, step = [], max(sum(e[2] for _, _, es in arcs for e in es) / parts, 1)
    for p, r, es in arcs:
        cur, size = [], 0
        for e in es:
            cur.append(e); size += e[2]
            if size >= step: out.append((p, r, (JOB, tuple(cur)))); cur, size = [], 0
        if cur: out.append((p, r, (JOB, tuple(cur))))
    return out, claimed


def idcl_shaders(ss, path, rel, ents, out):
    """A range of an IDCL archive's renderProgResource entries (jobs), each Oodle-decoded when compressed and scanned for NVN GLSLC outputs"""
    with ss.open(path, 'rb') as f:
        for name, doff, csz, usz in ents:
            d = read(f, doff, csz, usz, ss.oodle)
            if len(d) != usz: ss.red(f'/{rel}/{name}: {len(d)} bytes decoded, the entry says {usz}')
            ss.glslc_shaders(d, f'/{rel}/{name}', need=False, sink=out, wide=True)


def scan(ss, path, rel, head, args, found, trees):
    idcl_shaders(ss, path, rel, args[2][1], found)
    return rel, ss.uniq_keys(found), ss.var_pairs(found), trees
