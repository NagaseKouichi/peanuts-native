# Visual Concepts 2K's ZIP archives in main's data (scan_main): *.shader members, one stage each.
# A reader of main's data for shader_split.py: shader_readers.py has the contract (MAIN)
import struct
import zlib

TAG = '#VC2K@'
KIND = 'Visual Concepts 2K shaders'
SINGLE_STAGE = (TAG,)
SH_MAGIC = 0xc69e1ce8


def record(ss, comp, method, usz, label, out):
    """A .shader ZIP member, stored (method 0), deflated (8) or Oodle (27, 32): u32 magic c69e1ce8, u32, u32 control length, u32 code length, then from +0x18
    the control section and the code area, one stage. A member that decodes to anything else is left"""
    if method == 0: dec = comp
    elif method == 8: dec = zlib.decompress(comp, -15)
    elif method in (27, 32): dec = ss.oodle(comp, usz)
    else: return
    if len(dec) < 0x18 or struct.unpack_from('<I', dec, 0)[0] != SH_MAGIC: return
    ctl_sz, code_sz = struct.unpack_from('<II', dec, 8)
    if 0x18 + ctl_sz + code_sz > len(dec): ss.red(f'{label}: VC2K shader truncated ({ctl_sz:#x}+{code_sz:#x} in {len(dec):#x})')
    ctl = dec[0x18:0x18 + ctl_sz]; code = dec[0x18 + ctl_sz:0x18 + ctl_sz + code_sz]
    if ctl[:4] != ss.CTL_MAGIC: ss.red(f'{label}: VC2K control magic {ctl[:4].hex()} != 34127698')
    st = ss.glslc_stage(ctl, code)
    why = ss.check(label, st, ctl, code) if st else 'no stage in the code area header'
    if why: ss.red(f'{label}: {why}')
    out.append((label, st, ctl, code))


def scan_main(ss, img, label):
    """The ZIP archives in main's data (found on NBA 2K26: 181 deflated ZIPs of UI, post-process and blit .shader members). A ZIP is found by its end record
    (PK 05 06) with its central directory right before it and a local header where the directory says it starts; only members named *.shader are decoded.
    Nothing is read from a main that holds no '.shader' at all"""
    if b'.shader' not in img: return []
    out = []; seen = set(); pos = 0
    while (ep := img.find(b'PK\x05\x06', pos)) >= 0 and ep + 22 <= len(img):
        pos = ep + 4
        cd_sz, cd_off = struct.unpack_from('<II', img, ep + 12)
        if not cd_sz or cd_sz > ep: continue
        cd_start = ep - cd_sz; zip_start = cd_start - cd_off
        if img[cd_start:cd_start + 4] != b'PK\x01\x02' or zip_start < 0 or img[zip_start:zip_start + 4] != b'PK\x03\x04': continue
        cd = img[cd_start:ep]; p = 0
        while p + 46 <= len(cd) and cd[p:p + 4] == b'PK\x01\x02':
            method = struct.unpack_from('<H', cd, p + 10)[0]
            csz, usz, nlen, elen, clen = struct.unpack_from('<IIHHH', cd, p + 20)
            lh = zip_start + struct.unpack_from('<I', cd, p + 42)[0]
            name = cd[p + 46:p + 46 + nlen]
            p += 46 + nlen + elen + clen
            if not name.endswith(b'.shader') or lh + 30 > len(img) or img[lh:lh + 4] != b'PK\x03\x04': continue
            ln, le = struct.unpack_from('<HH', img, lh + 26)
            doff = lh + 30 + ln + le
            if doff + csz > len(img) or (doff, csz, usz, method) in seen: continue
            seen.add((doff, csz, usz, method))
            record(ss, bytes(img[doff:doff + csz]), method, usz, f'{label}{TAG}{doff:x}+{csz:x}+{usz:x}+{method}', out)
    return out
