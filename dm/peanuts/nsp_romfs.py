#!/usr/bin/env python3
"""Read-only RomFS view over encrypted NSP/XCI dumps via libnximport (ctypes), for dm/tools/romfs.py.

Paths are named `<direct_dir>/nsp-direct.tsv:romfs[/<subpath>]` or
`<direct_dir>/nsp-direct.tsv:aoc/<index>[/<subpath>]`, mirroring NUP's `<file>.nup:<selector>[/<subpath>]`.
`nsp-direct.tsv` is written by `nximport_extract_exefs()` and lists the base, optional update, and optional
add-on dump paths; zero RomFS bytes are copied on disk.

Requires `libnximport.so` (Android/Linux), `libnximport.dll` (Windows), or `libnximport.dylib` (macOS)
(override with `DM_NXIMPORT_LIB`), and `DM_NX_KEYS=<prod.keys>`.
"""
import ctypes
import errno
import io
import os
import sys
import tempfile
import threading
from pathlib import Path

MANIFEST = 'nsp-direct.tsv'
_MARKER = MANIFEST + ':'


class Error(ValueError):
    pass


class _NxRomfsEnt(ctypes.Structure):
    _fields_ = [
        ('size', ctypes.c_uint64),
        ('first', ctypes.c_uint64),
        ('name_off', ctypes.c_uint32),
        ('name_len', ctypes.c_uint16),
        ('is_dir', ctypes.c_uint8),
        ('pad', ctypes.c_uint8),
    ]


_lib_lock = threading.Lock()
_lib = None


def _load_lib():
    global _lib
    if _lib is not None:
        return _lib
    with _lib_lock:
        if _lib is not None:
            return _lib
        cands = []
        env_lib = os.environ.get('DM_NXIMPORT_LIB', '').strip()
        if env_lib:
            cands.append(env_lib)
        if sys.platform == 'win32':
            names = ['libnximport.dll', 'nximport.dll']
        elif sys.platform == 'darwin':
            names = ['libnximport.dylib']
        else:
            names = ['libnximport.so']
        cands.extend(names)
        here = Path(__file__).resolve().parent
        for nm in names:
            cands.append(str(here / 'import' / 'build' / nm))
        last_err = None
        for cand in cands:
            try:
                lib = ctypes.CDLL(cand)
                lib.nximport_last_error.restype = ctypes.c_char_p
                lib.nximport_last_error.argtypes = []
                lib.nximport_keys.restype = ctypes.c_int
                lib.nximport_keys.argtypes = [ctypes.c_char_p]
                lib.nximport_romfs_open.restype = ctypes.c_void_p
                lib.nximport_romfs_open.argtypes = [ctypes.c_char_p]
                lib.nximport_romfs_close.restype = None
                lib.nximport_romfs_close.argtypes = [ctypes.c_void_p]
                lib.nximport_romfs_count.restype = ctypes.c_uint64
                lib.nximport_romfs_count.argtypes = [ctypes.c_void_p]
                lib.nximport_romfs_entries.restype = ctypes.POINTER(_NxRomfsEnt)
                lib.nximport_romfs_entries.argtypes = [ctypes.c_void_p]
                lib.nximport_romfs_names.restype = ctypes.POINTER(ctypes.c_char)
                lib.nximport_romfs_names.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_uint64)]
                lib.nximport_romfs_find.restype = ctypes.c_int64
                lib.nximport_romfs_find.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
                lib.nximport_romfs_read.restype = ctypes.c_int64
                lib.nximport_romfs_read.argtypes = [ctypes.c_void_p, ctypes.c_uint64, ctypes.c_uint64, ctypes.c_void_p, ctypes.c_size_t]
                _lib = lib
                return lib
            except OSError as e:
                last_err = e
        raise Error(f'cannot load libnximport ({last_err}); set DM_NXIMPORT_LIB or ensure libnximport is on the library path')


def _last_error(lib):
    s = lib.nximport_last_error()
    return s.decode('utf-8', errors='replace') if s else 'unknown error'


class Manifest:
    def __init__(self, path, title_id, version, base, update, aoc):
        self.path = path
        self.title_id = title_id
        self.version = version
        self.base = base
        self.update = update
        self.aoc = aoc   # {index: (dlc_tid_int, file_path)}

    def romfs_spec(self):
        files = []
        if self.base:
            files.append(self.base)
        if self.update and self.update not in files:
            files.append(self.update)
        if not files:
            raise Error(f'{self.path}: no base or update path')
        return 'nsp:' + '|'.join(files)

    def aoc_spec(self, index):
        entry = self.aoc.get(index)
        if not entry:
            raise FileNotFoundError(f'{self.path}: no add-on content {index}')
        return f'nsp:{entry[1]}|aoc/{index}'


def parse_manifest(path):
    p = os.path.abspath(os.fsdecode(path))
    if not os.path.isfile(p):
        raise FileNotFoundError(p)
    fmt = None
    title_id = ''
    version = 0
    base = None
    update = None
    aoc = {}
    with open(p, 'r', encoding='utf-8') as f:
        for raw in f:
            line = raw.rstrip('\r\n')
            if not line or line.startswith('#'):
                continue
            cols = line.split('\t')
            k = cols[0]
            if k == 'format' and len(cols) >= 2:
                fmt = cols[1].strip()
            elif k == 'title_id' and len(cols) >= 2:
                title_id = cols[1].strip().upper()
            elif k == 'version' and len(cols) >= 2:
                version = int(cols[1].strip())
            elif k == 'base' and len(cols) >= 2:
                base = cols[1]
            elif k == 'update' and len(cols) >= 2:
                update = cols[1]
            elif k == 'aoc' and len(cols) >= 4:
                idx = int(cols[1].strip())
                tid = int(cols[2].strip(), 16)
                aoc[idx] = (tid, cols[3])
    if fmt != '1':
        raise Error(f'{p}: unsupported nsp-direct format {fmt!r}')
    return Manifest(p, title_id, version, base, update, aoc)


def split(path):
    """Splits `<dir>/nsp-direct.tsv:<selector>[/<subpath>]` into (manifest_path, selector, subpath), or None."""
    p = os.fsdecode(path)
    i = p.rfind(_MARKER)
    if i < 0:
        return None
    manifest = p[:i + len(MANIFEST)]
    rest = p[i + len(_MARKER):].replace('\\', '/').strip('/')
    if rest == 'romfs' or rest.startswith('romfs/'):
        return manifest, 'romfs', rest[6:] if rest.startswith('romfs/') else ''
    if rest.startswith('aoc/'):
        parts = rest.split('/', 2)
        if len(parts) >= 2 and parts[1].isdigit():
            return manifest, f'aoc/{parts[1]}', parts[2] if len(parts) == 3 else ''
    raise Error(f'{p}: unknown direct NSP selector {rest!r} (expected romfs or aoc/<index>)')


class _NspHandle:
    """Owns an open C NxRomfs* handle and exposes fast indexed tree access."""

    def __init__(self, spec, stat_obj):
        self.lib = _load_lib()
        self.spec = spec
        self.stat = stat_obj
        h = self.lib.nximport_romfs_open(spec.encode('utf-8'))
        if not h:
            raise OSError(errno.EIO, f'{spec}: {_last_error(self.lib)}')
        self.h = h
        self.n = int(self.lib.nximport_romfs_count(h))
        self._ents = self.lib.nximport_romfs_entries(h)
        pool_sz = ctypes.c_uint64(0)
        pool_ptr = self.lib.nximport_romfs_names(h, ctypes.byref(pool_sz))
        self._pool = ctypes.string_at(pool_ptr, int(pool_sz.value)) if pool_sz.value else b''
        self._kids_cache = {}

    def close(self):
        if self.h:
            self.lib.nximport_romfs_close(self.h)
            self.h = None

    def __del__(self):
        try:
            self.close()
        except Exception:
            pass

    def entry_raw(self, k):
        if k < 0 or k >= self.n:
            raise FileNotFoundError(f'entry {k} out of range')
        return self._ents[k]

    def name_str(self, k):
        e = self._ents[k]
        return os.fsdecode(self._pool[e.name_off:e.name_off + e.name_len])

    def find(self, relative):
        if not relative:
            return 0
        k = int(self.lib.nximport_romfs_find(self.h, relative.encode('utf-8')))
        if k < 0:
            # Distinguish NotADirectoryError from FileNotFoundError cleanly
            cur = 0
            prefix = ''
            for part in relative.split('/'):
                if not part or part == '.':
                    continue
                if not self._ents[cur].is_dir:
                    raise NotADirectoryError(relative)
                prefix = part if not prefix else prefix + '/' + part
                nxt = int(self.lib.nximport_romfs_find(self.h, prefix.encode('utf-8')))
                if nxt < 0:
                    raise FileNotFoundError(relative)
                cur = nxt
            raise FileNotFoundError(relative)
        return k

    def children(self, k):
        cached = self._kids_cache.get(k)
        if cached is not None:
            return cached
        e = self.entry_raw(k)
        if not e.is_dir:
            raise NotADirectoryError(self.spec)
        first = int(e.first)
        count = int(e.size)
        out = [(self.name_str(j), j) for j in range(first, first + count)]
        self._kids_cache[k] = out
        return out

    def read_at(self, k, off, buf, n):
        if n <= 0:
            return 0
        got = int(self.lib.nximport_romfs_read(self.h, k, off, buf, n))
        if got < 0:
            raise OSError(errno.EIO, f'{self.spec}: {_last_error(self.lib)}')
        return got


class _NspFile(io.RawIOBase):
    """Read-only seekable file over one entry in an encrypted NSP/XCI RomFS.
    Lazy-spills to an unlinked TemporaryFile only if a caller calls fileno() (for romfs.mmap)."""

    copies_on_fileno = True   # PEANUTS (#1821): romfs.mmap.whole reads such a file with slices rather than copy all of it for a map

    def __init__(self, handle, k, fd_ranges):
        self._handle = handle
        self._k = k
        self._length = int(handle.entry_raw(k).size)
        self._pos = 0
        self._fd_ranges = fd_ranges
        self._tmp = None
        self._tmp_fd = None

    def readable(self):
        return True

    def seekable(self):
        return True

    def tell(self):
        return self._pos

    def seek(self, offset, whence=0):
        pos = offset + (self._pos if whence == 1 else self._length if whence == 2 else 0)
        if whence not in (0, 1, 2) or pos < 0:
            raise ValueError('invalid seek')
        self._pos = pos
        return pos

    def readinto(self, buffer):
        if self._pos >= self._length:
            return 0
        mv = memoryview(buffer).cast('B')
        want = min(len(mv), self._length - self._pos)
        if want <= 0:
            return 0
        arr = (ctypes.c_char * want).from_buffer(mv)
        got = self._handle.read_at(self._k, self._pos, arr, want)
        self._pos += got
        return got

    def fileno(self):
        if self._tmp is None:
            tmp = tempfile.TemporaryFile()
            rem = self._length
            off = 0
            chunk = 1 << 20
            buf = (ctypes.c_char * min(chunk, max(1, rem)))()
            while rem > 0:
                want = min(chunk, rem)
                got = self._handle.read_at(self._k, off, buf, want)
                if got <= 0:
                    break
                tmp.write(memoryview(buf)[:got])
                off += got
                rem -= got
            tmp.flush()
            self._tmp = tmp
            self._tmp_fd = tmp.fileno()
            if self._fd_ranges is not None:
                self._fd_ranges[self._tmp_fd] = (0, self._length)
        return self._tmp_fd

    def close(self):
        if not self.closed:
            if self._tmp is not None:
                if self._fd_ranges is not None and self._tmp_fd is not None:
                    self._fd_ranges.pop(self._tmp_fd, None)
                self._tmp.close()
                self._tmp = None
                self._tmp_fd = None
        super().close()


class _NspView:
    """Adapter matching dm/tools/romfs.py's Image/View protocol."""

    def __init__(self, handle, path, fd_ranges):
        self._handle = handle
        self.path = path
        self.stat = handle.stat
        self._fd_ranges = fd_ranges

    def find(self, relative):
        return self._handle.find(relative)

    def entry(self, k):
        e = self._handle.entry_raw(k)
        return 0, 0 if e.is_dir else int(e.size), 0, 0, 0 if e.is_dir else 1, 0

    def children(self, k):
        return self._handle.children(k)

    def open_raw(self, k):
        return _NspFile(self._handle, k, self._fd_ranges)

    def ino(self, k):
        return int(k) + 1


_cache_lock = threading.Lock()
_handle_cache = {}
_MAX_CACHE = 8


def _open_cached(spec, stat_obj):
    keys_env = os.environ.get('DM_NX_KEYS', '')
    key = (spec, keys_env, stat_obj.st_mtime_ns, stat_obj.st_size)
    with _cache_lock:
        h = _handle_cache.get(key)
        if h is not None:
            return h
    h = _NspHandle(spec, stat_obj)
    with _cache_lock:
        if len(_handle_cache) >= _MAX_CACHE:
            old_key = next(iter(_handle_cache))
            old = _handle_cache.pop(old_key)
            old.close()
        _handle_cache[key] = h
    return h


def clear_cache():
    with _cache_lock:
        for h in _handle_cache.values():
            h.close()
        _handle_cache.clear()


def resolve(path, fd_ranges=None):
    """Resolves `<dir>/nsp-direct.tsv:<romfs|aoc/N>[/<subpath>]` -> (_NspView, subpath), or None."""
    parts = split(path)
    if parts is None:
        return None
    manifest_path, selector, subpath = parts
    m = parse_manifest(manifest_path)
    st = os.stat(manifest_path)
    if selector == 'romfs':
        spec = m.romfs_spec()
    elif selector.startswith('aoc/'):
        spec = m.aoc_spec(int(selector[4:]))
    else:
        raise Error(f'{path}: unsupported selector {selector!r}')
    handle = _open_cached(spec, st)
    return _NspView(handle, manifest_path, fd_ranges), subpath
