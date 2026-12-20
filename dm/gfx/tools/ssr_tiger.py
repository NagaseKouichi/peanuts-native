# Crystal Dynamics' TAFS version 3 .tiger sets (Tomb Raider: Definitive Edition): the set's index (its .manifest.bin, else its .000.tiger) lists DRM records (version 22) in
# its parts; each record's type 9 sections are CDRM sections (zlib blocks) holding BAAD entries, each a shader's code area and control section, one stage each.
# Only the indexes, the DRM tables and one CDRM section at a time are read, never a whole part (they run to several GB). jobs makes one archive job per 512 sections of a part.
# A reader of shader_split.py: shader_readers.py has the contract and the order
import re
import struct
import zlib

MAGICS = ()
JOB = 'TIGER'
SINGLE_STAGE = ('#TIGER@',)

TAFS_HDR = struct.Struct('<4sIIII32s')
TAFS_ENT = struct.Struct('<IIII')
DRM_HDR = struct.Struct('<8I')
DRM_SEC = struct.Struct('<5I')
DRM_LOC = struct.Struct('<4I')
CDRM_HDR = struct.Struct('<4sIII')
CDRM_BLK = struct.Struct('<II')

TAFS_MAGIC = b'TAFS'
TAFS_VERSION = 3
DRM_VERSION = 22
DRM_TYPE_SHADER = 9
CDRM_MAGIC = b'CDRM'
BAAD_MAGIC = b'\x0d\xf0\xad\xba'
CTL_MAGIC = b'\x34\x12\x76\x98'
GFX_MAGIC = b'\x78\x56\x34\x12'
CS_MAGIC = b'\x79\x56\x34\x12'
SPH_STAGE = {1: 'vs', 2: 'hs', 3: 'ds', 4: 'gs', 5: 'ps'}

CHUNK_SIZE = 1 << 20
MAX_INDEX_ENTRIES = 1 << 24
MAX_CDRM_BYTES = 256 << 20
LOCATORS_PER_JOB = 512
SET_RE = re.compile(r'^(.*?)(?:\.manifest\.bin|\.(\d{3})\.tiger)$', re.IGNORECASE)


def _read_exact(f, size):
    if size <= CHUNK_SIZE:
        return f.read(size)
    parts = []
    left = size
    while left:
        chunk = f.read(min(left, CHUNK_SIZE))
        if not chunk:
            break
        parts.append(chunk)
        left -= len(chunk)
    return b''.join(parts)


def _read_at(f, offset, size):
    f.seek(offset)
    return _read_exact(f, size)


def parse_tafs_header(header):
    if len(header) < TAFS_HDR.size:
        return None
    magic, version, n_parts, n_files, zero, platform = TAFS_HDR.unpack_from(header, 0)
    if magic != TAFS_MAGIC or version != TAFS_VERSION or not 0 < n_parts <= 0x7ff or zero or n_files > MAX_INDEX_ENTRIES:
        return None
    return n_parts, n_files, platform.split(b'\0', 1)[0].decode('latin1', 'replace')


def _read_index(ss, path):
    with ss.open(path, 'rb') as f:
        header = f.read(TAFS_HDR.size)
        parsed = parse_tafs_header(header)
        if parsed is None:
            return None
        n_parts, n_files, _ = parsed
        table = _read_exact(f, n_files * TAFS_ENT.size)
    if len(table) != n_files * TAFS_ENT.size:
        return None
    return n_parts, [TAFS_ENT.unpack_from(table, i * TAFS_ENT.size) for i in range(n_files)]


def _drm_type9(f, offset, size):
    if size < DRM_HDR.size:
        return ()
    header = _read_at(f, offset, DRM_HDR.size)
    if len(header) != DRM_HDR.size:
        return ()
    version, n1, n2, _, _, _, nsec, _ = DRM_HDR.unpack(header)
    if version != DRM_VERSION or not 0 < nsec <= 1 << 20:
        return ()
    locator_offset = DRM_HDR.size + nsec * DRM_SEC.size + n1 + n2
    if locator_offset + nsec * DRM_LOC.size != size:
        return ()
    sections = _read_at(f, offset + DRM_HDR.size, nsec * DRM_SEC.size)
    locators = _read_at(f, offset + locator_offset, nsec * DRM_LOC.size)
    if len(sections) != nsec * DRM_SEC.size or len(locators) != nsec * DRM_LOC.size:
        return ()
    out = []
    for i in range(nsec):
        _, section_type, _, _, _ = DRM_SEC.unpack_from(sections, i * DRM_SEC.size)
        if section_type != DRM_TYPE_SHADER:
            continue
        _, packed, stored_size, _ = DRM_LOC.unpack_from(locators, i * DRM_LOC.size)
        part, part_offset = packed & 0x7ff, packed & ~0x7ff
        if stored_size:
            out.append((part, part_offset, stored_size))
    return out


def _decompress_cdrm(blob):
    if len(blob) < CDRM_HDR.size:
        raise ValueError('CDRM header is cut')
    magic, zero, n_blocks, zero2 = CDRM_HDR.unpack_from(blob, 0)
    if magic != CDRM_MAGIC or zero or zero2 or n_blocks > (len(blob) - CDRM_HDR.size) // CDRM_BLK.size:
        raise ValueError(f'not a CDRM header ({magic!r}, {n_blocks} blocks)')
    position = (CDRM_HDR.size + n_blocks * CDRM_BLK.size + 15) & ~15
    parts = []
    for i in range(n_blocks):
        word0, stored_size = CDRM_BLK.unpack_from(blob, CDRM_HDR.size + i * CDRM_BLK.size)
        if position + stored_size > len(blob):
            raise ValueError(f'CDRM block {i} runs past the section')
        chunk = blob[position:position + stored_size]
        if (word0 & 0xff) == 2:
            try:
                chunk = zlib.decompress(chunk)
            except zlib.error as e:
                raise ValueError(f'CDRM block {i}: {e}') from e
        parts.append(chunk)
        position = (position + stored_size + 15) & ~15
    return b''.join(parts)


def _stage(code):
    if len(code) < 0x34:
        return None
    if code[:4] == CS_MAGIC:
        return 'cs'
    if code[:4] != GFX_MAGIC:
        return None
    word = struct.unpack_from('<I', code, 0x30)[0]
    return 'vs' if (word >> 10) & 0xf == 0 and word & 0x1f == 1 else SPH_STAGE.get((word >> 10) & 0xf)


def _type9_shaders(payload, label, out):
    if len(payload) < 12:
        return 0
    subversion, table_size, _ = struct.unpack_from('<3I', payload, 0)
    if subversion not in (1, 2) or table_size % 4 or table_size > len(payload) - 12:
        return 0
    offsets = struct.unpack_from(f'<{table_size // 4}I', payload, 12)
    found = 0
    for relative in offsets:
        if relative == 0xffffffff:
            continue
        entry_offset = 4 + relative
        if entry_offset + 8 > len(payload) or payload[entry_offset:entry_offset + 4] != BAAD_MAGIC:
            continue
        entry_size = struct.unpack_from('<I', payload, entry_offset + 4)[0]
        entry_end = entry_offset + entry_size
        if entry_end > len(payload) or entry_end <= entry_offset + 8:
            continue
        search = entry_offset + 8
        while True:
            control_offset = payload.find(CTL_MAGIC, search, entry_end)
            if control_offset < 0:
                break
            if control_offset + 0x708 <= entry_end:
                control_size = struct.unpack_from('<I', payload, control_offset + 0x20)[0]
                code_size = struct.unpack_from('<I', payload, control_offset + 0x704)[0]
                code_offset = control_offset - code_size
                if control_offset + control_size == entry_end and code_offset >= entry_offset + 8:
                    control = payload[control_offset:control_offset + control_size]
                    code = payload[code_offset:control_offset]
                    stage = _stage(code)
                    if stage and control[:4] == CTL_MAGIC and len(control) >= 0x24 and struct.unpack_from('<I', control, 0x704)[0] == len(code):
                        out.append((f'{label}@{entry_offset:#x}', stage, control, code))
                        found += 1
                    break
            search = control_offset + 4
    return found


def shaders(ss, path, rel, locators, out):
    with ss.open(path, 'rb') as f:
        for offset, stored_size in locators:
            try:
                if stored_size > MAX_CDRM_BYTES:
                    raise ValueError(f'CDRM section of {stored_size} bytes is too large')
                blob = _read_at(f, offset, stored_size)
                if len(blob) != stored_size:
                    raise ValueError(f'{stored_size} bytes at {offset:#x} are missing')
                _type9_shaders(_decompress_cdrm(blob), f'/{rel}#TIGER@{offset:#x}', out)
            except (OSError, ValueError, struct.error) as e:
                print(f'[RED] /{rel}@{offset:#x}: {e}; not scanned', flush=True)


def _candidate_sets(ss, files):
    sets = {}
    for path, rel in files:
        match = SET_RE.match(ss.os.path.basename(path))
        if match:
            sets.setdefault((ss.os.path.dirname(path), match.group(1)), rel)
    return sets


def jobs(ss, files):
    """The TAFS sets among files ((path, rel), ...) → ([(part path, rel, (JOB, ((offset, stored size), ...))), ...], the set's file paths, which the split does not read whole)"""
    found_jobs, seen = [], set()
    for (directory, stem), sample_rel in sorted(_candidate_sets(ss, files).items()):
        manifest = ss.os.path.join(directory, stem + '.manifest.bin')
        part0 = ss.os.path.join(directory, stem + '.000.tiger')
        index_path = manifest if ss.os.path.exists(manifest) else part0
        if not ss.os.path.exists(index_path):
            continue
        try:
            parsed = _read_index(ss, index_path)
        except (OSError, ValueError, struct.error) as e:
            print(f'[RED] /{sample_rel}: the TAFS index cannot be read ({e}); its shaders are left out', flush=True)
            continue
        if parsed is None:
            continue
        n_parts, entries = parsed
        parts = [None] * n_parts
        for i in range(n_parts):
            path = ss.os.path.join(directory, f'{stem}.{i:03d}.tiger')
            if ss.os.path.exists(path):
                parts[i] = path
        if not any(parts):
            continue
        for path in [manifest] + parts:
            if path and ss.os.path.exists(path):
                seen.add(path)
        rel_dir = sample_rel.rsplit('/', 1)[0] if '/' in sample_rel else ''
        handles, locators, seen_drm, bad = {}, {}, set(), 0
        try:
            for _, _, size, packed in entries:
                part, offset = packed & 0x7ff, packed & ~0x7ff
                if part >= n_parts or parts[part] is None or size < DRM_HDR.size:
                    continue
                key = (part, offset, size)
                if key in seen_drm:
                    continue
                seen_drm.add(key)
                f = handles.get(part)
                if f is None:
                    f = handles[part] = ss.open(parts[part], 'rb')
                try:
                    refs = _drm_type9(f, offset, size)
                except (OSError, struct.error):
                    bad += 1
                    continue
                for locator_part, locator_offset, stored_size in refs:
                    if locator_part >= n_parts or parts[locator_part] is None or stored_size > MAX_CDRM_BYTES:
                        continue
                    locators.setdefault(locator_part, set()).add((locator_offset, stored_size))
        finally:
            for f in handles.values():
                f.close()
        if bad:
            print(f'[RED] /{sample_rel}: {bad} DRM record(s) could not be read; their shaders are left out', flush=True)
        for part in sorted(locators):
            path = parts[part]
            rel = (rel_dir + '/' if rel_dir else '') + ss.os.path.basename(path)
            items = sorted(locators[part])
            for start in range(0, len(items), LOCATORS_PER_JOB):
                found_jobs.append((path, rel, (JOB, tuple(items[start:start + LOCATORS_PER_JOB]))))
    return found_jobs, seen


def scan(ss, path, rel, head, args, found, trees):
    shaders(ss, path, rel, args[2][1], found)
    return rel, ss.uniq_keys(found), ss.var_pairs(found), trees
