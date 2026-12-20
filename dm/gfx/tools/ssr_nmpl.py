# The Nmpl engine's NMPL_NVN shader records (Village in the Shade): one stage each, 'NMPL_NVN', two bytes, 'SHADER', then u32 +0x14 control section offset
# and +0x18 code area offset (from the record's start), +0x20 control length, +0x24 code length. They sit uncompressed in the .fxdat members of the engine's
# FAFULLFS archives and are built into its renderer NRO, whose magic lies past the head: a .nro is opened by name, and a file without a record goes on
# to the whole-file scan (None). A record names no partner stage, so every one is a program of one stage.
# A reader of shader_split.py: shader_readers.py has the contract and the order
import re

MAGICS = ((0, b'FAFULLFS'),)
JOB = None
TAG = '#NMPL@'
SINGLE_STAGE = (TAG,)
NMPL = b'NMPL_NVN'
CHUNK = 1 << 24


def takes(ss, path, rel, head, args):
    return head[:8] == b'FAFULLFS' or rel.lower().endswith('.nro')


def records(ss, d, label):
    out = []
    for m in re.finditer(NMPL, d):
        h = m.start()
        if d[h + 10:h + 16] != b'SHADER': continue
        oc, og, _, nc, ng = ss.field(d, '<5I', h + 0x14, f'{label} NMPL @{h:#x}')
        ctl, code = ss.span(d, h + oc, nc, f'{label} NMPL @{h:#x} control section'), ss.span(d, h + og, ng, f'{label} NMPL @{h:#x} code area')
        st = ss.glslc_stage(ctl, code); why = ss.check(label, st, ctl, code) if st else 'no stage'
        if why: ss.red(f'{label} NMPL @{h:#x}: {why}')
        out.append((f'{label}{TAG}{h:#x}', st, ctl, code))
    return out


def scan(ss, path, rel, head, args, found, trees):
    with ss.open(path, 'rb') as f:   # through the split's open: a file inside a .nup (the phone's Prepare) has no descriptor to map
        tail = b''
        while chunk := f.read(CHUNK):   # looked for in pieces first: the engine's texture archive is most of the RomFS, and has no record
            if NMPL in tail + chunk: break
            tail = chunk[-len(NMPL) + 1:]
        else: return None
        f.seek(0); d = f.read()
    got = records(ss, d, '/' + rel)
    if not got: return None
    found += got
    return rel, ss.uniq_keys(found), ss.var_pairs(found), trees
