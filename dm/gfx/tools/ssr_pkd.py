# A Double Eleven pack (Red Dead Redemption's d11extra/langselect.pkdswitch, the language screen before the boot): GLSLC outputs in its zlib members (pkd_shaders).
# A reader of shader_split.py: shader_readers.py has the contract and the order
#
# u32 3, u32 0, u32 member count, then the members as zlib streams back to back to the file's end (the .pkiswitch beside it indexes the same offsets). The
# screen's two shaders are whole GLSLC outputs among its fonts and texts. The header is too plain to claim a file by itself, so only a .pkdswitch is read.
import struct
import zlib

PKD = b'\x03\x00\x00\x00\x00\x00\x00\x00'
GLSLC = b'\x91\x68\x86\x19'
MAGICS = ((0, PKD),)
JOB = None


def takes(ss, path, rel, head, args):
    return head[:8] == PKD and rel.endswith('.pkdswitch')


def pkd_shaders(ss, d, rel):
    found, o, v = [], 12, memoryview(d)
    for _ in range(struct.unpack_from('<I', d, 8)[0]):
        z = zlib.decompressobj()
        try: m = z.decompress(v[o:])
        except zlib.error: ss.red(f'{rel}: member at {o:#x} is not a zlib stream; the rest of the pack is not read'); break
        if not z.eof: ss.red(f'{rel}: member at {o:#x} ends early; the rest of the pack is not read'); break
        if GLSLC in m: found += ss.glslc_shaders(m, f'/{rel}#ZLIB@{o:#x}', need=False)
        o = len(d) - len(z.unused_data)
    return found


def scan(ss, path, rel, head, args, found, trees):
    with ss.open(path, 'rb') as f: found += pkd_shaders(ss, f.read(), rel)
    return rel, ss.uniq_keys(found), ss.var_pairs(found), trees
