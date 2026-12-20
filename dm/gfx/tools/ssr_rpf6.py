# A RAGE RPF6 archive (Red Dead Redemption): the programs of its rgxd effects, members found by their zstd frames (rpf6_shaders).
# A reader of shader_split.py: shader_readers.py has the contract and the order
#
# The TOC and name table are AES-encrypted under a key main does not hold as plain bytes (no 32-byte window of main, at any byte offset, nor any pair of
# 16-byte literals its code stores together, decrypts shaders.rpf's TOC to a plausible root entry), but every member's data is one zstd frame, stored as it is.
# So the members are found by their frame magic and told apart by their first decoded bytes: an effect is 'rgxd' (grmShader). Each of its programs is a record
# {magic 0x19866891, u32 code length, u32 control length, code area, control section}: shaders.rpf holds 131 frames, 3,413 programs (vertex and pixel; no
# compute), every one with the code length its control +0x704 gives. The record magic is the GLSLC output's, but the record is not a GLSLC output (no output
# header), so glslc_shaders does not read it.
import re
import struct

RPF6, RGXD, RGXD_REC = b'RPF6', b'rgxd', b'\x91\x68\x86\x19'
RGXD_MAX = 64 << 20   # the largest effect in shaders.rpf decodes to 1.55 MB; a frame claiming more is not an effect
MAGICS = ((0, RPF6),)
JOB = None


def rpf6_members(ss, d):
    """(offset of the frame, decoded member) of every zstd frame in RPF6 archive d whose member starts with 'rgxd'. A frame magic inside other compressed data,
    or a frame that does not decode, is skipped: only the first four decoded bytes are asked for before a member is decoded whole"""
    z = ss.zstd_mod()
    for m in re.finditer(re.escape(ss.ZSTD_MAGIC), d):
        o = m.start()
        try:
            if z.ZstdDecompressor().decompress(d[o:o + 0x10000], max_length=4) != RGXD: continue
            dec, out, p = z.ZstdDecompressor(), [], o
            while not dec.eof and p < len(d) and sum(map(len, out)) <= RGXD_MAX:
                out.append(dec.decompress(d[p:p + (1 << 20)])); p += 1 << 20
        except z.ZstdError: continue
        if dec.eof: yield o, b''.join(out)


def rgxd_shaders(ss, d, label):
    """The programs of a RAGE effect (rgxd): each control section with the code area right before it, which its record header names → [(where, stage, control, code)]"""
    out = []
    for m in re.finditer(re.escape(ss.CTL_MAGIC), d):
        c = m.start()
        if c + 0x708 > len(d): continue
        n = struct.unpack_from('<I', d, c + 0x704)[0]
        h = c - n - 12
        if h < 0 or d[h:h + 4] != RGXD_REC or struct.unpack_from('<I', d, h + 4)[0] != n: continue
        nctl = struct.unpack_from('<I', d, h + 8)[0]
        ctl, code = d[c:c + nctl], d[c - n:c]
        st = ss.glslc_stage(ctl, code)
        why = ss.check(label, st, ctl, code) if st else 'no stage'
        if not why: out.append((f'{label}#RGXD@{h:#x}', st, ctl, code))
        else: print(f'[RED] {label} program @{h:#x}: {why}; left out', flush=True)
    return out


def rpf6_shaders(ss, path, rel, found):
    from romfs import mmap   # mapped, not read: audio_switch.rpf is 6.2 GB
    with ss.open(path, 'rb') as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as d:
        for o, member in rpf6_members(ss, d): found += rgxd_shaders(ss, member, f'/{rel}#ZSTD@{o:#x}')


def scan(ss, path, rel, head, args, found, trees):
    rpf6_shaders(ss, path, rel, found)
    return rel, ss.uniq_keys(found), ss.var_pairs(found), trees
