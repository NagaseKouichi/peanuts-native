# BL's scrambled ZIP shader archive (Data/Shaders/Shader.dat, Tactics Ogre: Reborn): one ARC\0\0\1 member holding GLSLC outputs,
# scrambled with a 3-bit circular shift and two repeating XOR tables (15 and 17 u32 words) stored consecutively in main.
# A reader of shader_split.py: shader_readers.py has the contract and the order
import io
import re
import struct
import zipfile
import zlib

MAGICS = ()
JOB = 'BL'
REL = 'Data/Shaders/Shader.dat'


def jobs(files, mains):
    """RomFS files named Data/Shaders/Shader.dat paired with the build's main NSO path(s) -> (jobs, archive paths)."""
    if not mains:
        return [], set()
    main_paths = tuple(mains)
    out = [(p, r, (JOB, main_paths)) for p, r in files if r == REL or r.endswith('/' + REL)]
    return out, {p for p, _, _ in out}


def bl_shader_archive(ss, data, image, label):
    """BL's Shader.dat wraps one ARC in a ZIP. Undo the three-bit circular shift and the two repeating XOR tables used by the game before it inflates the member.
    The ZIP magic identifies word 8 of the first table in main. The second table follows the first, and the recovered ZIP header and member CRC verify the candidate."""
    if len(data) < 30:
        return []
    shifted = bytes(((a << 3) & 0xff) | (b >> 5) for a, b in zip(data, data[1:] + data[:1]))
    marker = (struct.unpack_from('<I', shifted)[0] ^ int.from_bytes(ss.ZIP, 'little')).to_bytes(4, 'little')
    for match in re.finditer(re.escape(marker), image):
        start = match.start() - 8 * 4
        if start < 0 or start % 4 or start + 32 * 4 > len(image):
            continue
        masks = struct.unpack_from('<32I', image, start)
        _, version_flags, method_time, date_crc = (word ^ masks[i + 8] for i, word in enumerate(struct.unpack_from('<4I', shifted)))
        if not 10 <= (version_flags & 0xffff) <= 63 or method_time & 0xffff not in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED):
            continue
        second_start = (date_crc >> 24) & 0x7f
        decoded = bytearray(shifted)
        for i, (word,) in enumerate(struct.iter_unpack('<I', shifted[:len(shifted) & ~3])):
            mask = masks[(8 + i) % 15]
            if i >= 4:
                mask ^= masks[15 + (second_start + i - 4) % 17]
            struct.pack_into('<I', decoded, i * 4, word ^ mask)
        try:
            with zipfile.ZipFile(io.BytesIO(decoded)) as archive:
                entries = archive.infolist()
                if len(entries) != 1 or entries[0].header_offset != 0:
                    continue
                member = entries[0]
                try:
                    raw = archive.read(member)
                except (ValueError, RuntimeError, zipfile.BadZipFile, zlib.error) as e:
                    ss.red(f'{label}: cannot decode BL shader archive: {e}')
        except (ValueError, RuntimeError, zipfile.BadZipFile, zlib.error):
            continue
        if not raw.startswith(b'ARC\0\0\1'):
            continue
        return ss.glslc_shaders(raw, f'{label}#{member.filename}')
    return []


def scan(ss, path, rel, head, args, found, trees):
    with ss.open(path, 'rb') as f:
        data = f.read()
    for main_path in args[2][1]:
        sh = bl_shader_archive(ss, data, ss.nso_image(main_path), '/' + rel)
        if sh:
            found += sh
            return rel, ss.uniq_keys(found), ss.var_pairs(found), trees
    return None
