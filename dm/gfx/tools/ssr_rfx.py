"""Remedy RFX shader containers, whose code/control records can be unaligned."""
import re
import struct

MAGICS = ((0, b'RFX '),)
JOB = None


def records(ss, data, label):
    if len(data) < 16 or data[:4] != b'RFX ' or struct.unpack_from('<I', data, 4)[0] != 9:
        return
    length = struct.unpack_from('<I', data, 12)[0]
    name = data[16:16 + length] if 0 < length < 128 else b''
    if len(name) != length or not name.endswith(b'.rfx') or any(c < 32 or c >= 127 for c in name):
        return
    end = 16 + length
    for match in re.finditer(re.escape(ss.CTL_MAGIC), data):
        c = match.start()
        if c < end or c + 0x708 > len(data):
            continue
        a = c - struct.unpack_from('<I', data, c + 0x704)[0]
        if a < end or a >= c:
            continue
        size = ss.ctl_len(data[c:c + 0x880])
        if size < 0x708 or c + size > len(data):
            continue
        ctl, code = data[c:c + size], data[a:c]
        stage = ss.glslc_stage(ctl, code)
        if stage and (code[:4] in (ss.GFX_MAGIC, ss.CS_MAGIC) or stage == 'cs') and not ss.check(label, stage, ctl, code):
            yield f'{label}#RFX@{a:#x}', stage, ctl, code
            end = c + size


def scan(ss, path, rel, head, args, found, trees):
    with ss.open(path, 'rb') as stream:
        data = stream.read()
    entries = list(records(ss, data, '/' + rel))
    if not entries:
        return None
    found.extend(entries)
    return rel, ss.uniq_keys(found), ss.var_pairs(found), trees
