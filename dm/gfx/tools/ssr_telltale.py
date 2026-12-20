"""Stored TTARCH2 archives containing Telltale Switch shader packs."""
import re
import struct
import zlib

MAGIC = b'NCTT'
MAGICS = ((0, MAGIC),)
JOB = None


def takes(ss, path, rel, head, args):
    return head.startswith(MAGIC) and rel.lower().endswith('_shaders_mem.ttarch2')


def scan(ss, path, rel, head, args, found, trees):
    with ss.open(path, 'rb') as f:
        telltale_shaders(ss, f.read(), '/' + rel, found)
    return rel, ss.uniq_keys(found), ss.var_pairs(found), trees


def telltale_shader_packs(ss, d, label):
    """The .t3fxpack entries of a stored TTARCH2 archive with a 4ATT index."""
    if len(d) < 24 or d[:4] != b'NCTT' or d[12:16] != b'4ATT':
        ss.red(f'{label}: unsupported Telltale shader archive header')
    names_size, count = struct.unpack_from('<II', d, 16)
    names = 24 + count * 28
    data = names + names_size
    if data > len(d):
        ss.red(f'{label}: truncated Telltale shader archive index')
    for record in range(24, names, 28):
        off, size, _, page, name = struct.unpack_from('<QIIHH', d, record + 8)
        start = names + (page << 16) + name
        end = d.find(b'\0', start, data)
        if end < 0 or data + off + size > len(d):
            ss.red(f'{label}: a Telltale archive entry is outside the archive')
        if d[start:end].lower().endswith(b'.t3fxpack'):
            yield d[data + off:data + off + size]


def telltale_shader_code(ss, d, label):
    """The shader pack's ZCTT stream uses independently deflated 64 KiB chunks."""
    if len(d) < 20 or d[:4] != b'ZCTT':
        ss.red(f'{label}: unsupported Telltale shader pack compression')
    chunk, count = struct.unpack_from('<II', d, 4)
    start = 12 + 8 * (count + 1)
    if chunk != 0x10000 or start > len(d) or not count:
        ss.red(f'{label}: invalid Telltale shader pack chunk table')
    offsets = struct.unpack_from(f'<{count + 1}Q', d, 12)
    if offsets[0] != start or offsets[-1] > len(d):
        ss.red(f'{label}: Telltale shader pack chunks are outside the pack')
    raw = bytearray()
    for a, b in zip(offsets, offsets[1:]):
        if not 0 < b - a <= chunk:
            ss.red(f'{label}: invalid Telltale shader pack chunk bounds')
        block = d[a:b]
        if len(block) != chunk:
            z = zlib.decompressobj(-15)
            block = z.decompress(block, chunk)
            if not z.eof or len(block) != chunk:
                ss.red(f'{label}: invalid Telltale shader pack deflate stream')
        raw.extend(block)
    return raw


def telltale_shaders(ss, d, label, found):
    """A graphics record has two length-prefixed buffers, the GPU code then the NVN control."""
    for pack in telltale_shader_packs(ss, d, label):
        raw = telltale_shader_code(ss, pack, label)
        for match in re.finditer(re.escape(ss.CTL_MAGIC), raw):
            c = match.start()
            if c < 4 or c + 0x708 > len(raw):
                continue
            nctl = struct.unpack_from('<I', raw, c - 4)[0]
            ncode = struct.unpack_from('<I', raw, c + 0x704)[0]
            g = c - 4 - ncode
            if g < 4 or ncode < 0x80 or not 0x760 <= nctl <= len(raw) - c or raw[g:g + 4] != ss.GFX_MAGIC:
                continue
            if struct.unpack_from('<I', raw, g - 4)[0] != ncode:
                continue
            where = f'{label}#T3FX@{g:#x}'
            ctl, code = bytes(raw[c:c + nctl]), bytes(raw[g:g + ncode])
            st = ss.sph_stage(code)
            if st and not ss.check(where, st, ctl, code):
                found.append((where, st, ctl, code))
