"""DMSYNC1 subset from dm/host/save_sync.c for Windows save directories."""
import hashlib
import io
import os
from pathlib import Path, PureWindowsPath
import struct
import tempfile

import windows_saves as saves
from windows_webdav import SyncError

HEADER = struct.Struct('<8sII32sq24s64s')
ENTRY = struct.Struct('<BBHHH Qq')
LIMIT = 256 * 1024 * 1024
ROOTS = ('save', 'save_device')


def validate(name):
    parts = name.split('/')
    if (parts[0] not in ROOTS or len(parts) > 128 or len(name.encode()) > 1024
            or any(not p or p.endswith((' ', '.')) or PureWindowsPath(p).is_reserved()
                   or any(ord(c) < 32 or c in '<>:"\\|?*' for c in p) for p in parts)):
        raise SyncError('Invalid file name in save snapshot.')
    return parts


def stamp(paths):
    """Commit publishes by replacing the entire directory."""
    result = []
    for path in paths:
        if any(saves._check(Path(str(path) + ext)) for ext in ('.nx-new', '.nx-old')):
            raise SyncError('Save publication pending. Wait for the game to finish recovery.')
        if saves._check(path):
            if not path.is_dir():
                raise SyncError('Expected a game save directory.')
            info = path.stat()
            result.append((info.st_ino, info.st_mtime_ns, info.st_ctime_ns))
        else:
            result.append(None)
    return tuple(result)


def _reader(name, flags):
    # A commit can rename the old directory while the background job reads it.
    # Use Windows delete sharing, then discard the snapshot if its identity changed.
    if os.name != 'nt':
        return os.open(name, flags)
    import ctypes
    import msvcrt
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    create = kernel.CreateFileW
    create.restype = ctypes.c_void_p
    handle = create(name, 0x80000000, 7, None, 3, 0x00200000, None)
    if handle == ctypes.c_void_p(-1).value:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        return msvcrt.open_osfhandle(handle, os.O_RDONLY | os.O_BINARY)
    except OSError:
        kernel.CloseHandle(ctypes.c_void_p(handle))
        raise


def pack(paths, title, device):
    before = stamp(paths)
    digest = hashlib.sha256()
    output = io.BytesIO()
    output.write(bytes(HEADER.size))
    count = files = saved = 0

    def walk(folder, prefix):
        nonlocal count, files, saved
        for item in sorted(folder.iterdir(), key=lambda f: f.name.encode()):
            if item.name == '.DS_Store':
                continue
            saves._check(item)
            name = prefix + '/' + item.name
            validate(name)
            raw = name.encode()
            info = item.stat()
            directory = item.is_dir()
            if not directory and not item.is_file():
                raise SyncError('Unsupported save file type.')
            size = 0 if directory else info.st_size
            modified = int(info.st_mtime)
            header = ENTRY.pack(1 if directory else 2, 0, len(raw), 0, 0, size, modified)
            count += 1
            if count > 100000 or output.tell() + len(header) + len(raw) + size + 8 > LIMIT:
                raise SyncError('Save exceeds the 256 MiB or 100,000 entry limit.')
            digest.update(header[:16] + raw)
            output.write(header + raw)
            if directory:
                walk(item, name)
            else:
                with open(item, 'rb', opener=_reader) as stream:
                    for block in iter(lambda: stream.read(1024 * 1024), b''):
                        if len(block) > size:
                            raise SyncError('Save changed during capture.')
                        digest.update(block)
                        output.write(block)
                        size -= len(block)
                if size:
                    raise SyncError('Incomplete save file.')
                files += 1
                saved = max(saved, modified)

    for path, prefix in zip(paths, ROOTS):
        if path.is_dir():
            walk(path, prefix)
    if before != stamp(paths):
        raise SyncError('Save changed during capture. Retry after commit.')
    if not files:
        return '', b'', 0
    key = digest.hexdigest()
    output.write(b'DMSYNCE\n')
    output.seek(0)
    output.write(HEADER.pack(b'DMSYNC1\n', 1, count, key[:32].encode(), saved, title.encode(),
                             device.encode()[:63].decode('utf-8', 'ignore').encode()))
    return key, output.getvalue(), saved


def unpack(data, title, content, stage, mounts):
    if not HEADER.size + 8 <= len(data) <= LIMIT:
        raise SyncError('Invalid save size.')
    magic, version, count, short, _, app, _ = HEADER.unpack_from(data)
    if (magic != b'DMSYNC1\n' or version != 1 or count > 100000 or short != content[:32].encode()
            or app.rstrip(b'\0') != title.encode() or data[-8:] != b'DMSYNCE\n'):
        raise SyncError('Invalid save format, title or digest.')
    pos = HEADER.size
    seen = set()
    for _ in range(count):
        if pos + ENTRY.size > len(data) - 8:
            raise SyncError('Truncated save entry.')
        kind, flags, length, guest, reserved, size, modified = ENTRY.unpack_from(data, pos)
        pos += ENTRY.size
        if (flags or guest or reserved or kind not in (1, 2) or (kind == 1 and size)
                or not 0 <= modified <= 253402300799 or pos + length + size > len(data) - 8):
            raise SyncError('Unsupported or corrupt save entry.')
        name = data[pos:pos + length].decode('utf-8')
        pos += length
        parts = validate(name)
        if len(parts) < 2 or parts[0] not in ROOTS[:mounts] or name.casefold() in seen:
            raise SyncError('Duplicate name or incompatible save mount.')
        seen.add(name.casefold())
        path = stage.joinpath(*parts)
        if kind == 1:
            path.mkdir()
        else:
            with path.open('xb') as stream:
                stream.write(memoryview(data)[pos:pos + size])
                stream.flush()
                os.fsync(stream.fileno())
            os.utime(path, (modified, modified))
        pos += size
    if pos != len(data) - 8 or pack([stage / r for r in ROOTS[:mounts]], title, '')[0] != content:
        raise SyncError('Save contents failed verification.')


def journal_path(main):
    return Path(str(main) + '.nx-restore')


def recover(main):
    """Roll back both mounts if interrupted before the final rename."""
    journal = journal_path(main)
    if not saves._check(journal):
        return
    if not saves._check(journal / 'pending'):
        raise SyncError(f'Unrecognized restore directory: {journal}')
    for index, dest in enumerate((main, Path(str(main) + '_device'))):
        old = journal / f'old{index}'
        missing = journal / f'missing{index}'
        if saves._check(old) or saves._check(missing):
            if saves._check(dest):
                dest.rename(journal / f'aborted{index}')
            if old.exists():
                old.rename(dest)
    journal.rename(journal.with_name(journal.name + '-recovered-' + os.urandom(6).hex()))


def restore(paths, title, data, content):
    """Caller holds both mount locks and has backed up the local snapshot."""
    main = paths[0]
    journal = journal_path(main)
    with tempfile.TemporaryDirectory(dir=main.parent, prefix='.cloud-') as temp:
        stage = Path(temp) / 'staged'
        stage.mkdir()
        for root in ROOTS[:len(paths)]:
            (stage / root).mkdir()
        unpack(data, title, content, stage, len(paths))
        (stage / 'pending').touch()
        stage.rename(journal)
        try:
            for i, dest in enumerate(paths):
                source = journal / ROOTS[i]
                if not dest.exists() and i and not any(source.iterdir()):
                    continue
                if saves._check(dest):
                    dest.rename(journal / f'old{i}')
                else:
                    (journal / f'missing{i}').touch()
                source.rename(dest)
            journal.rename(Path(temp) / 'completed')
        except BaseException:
            recover(main)
            raise
