"""Android-compatible Windows save paths and non-destructive first-use migration."""

from contextlib import contextmanager, ExitStack
import hashlib
import json
import mmap
import os
from pathlib import Path
import re
import shutil
import stat
import struct
import tempfile

import nso_syms


def application_id(title):
    if not re.fullmatch('[0-9A-Fa-f]{16}', title):
        raise ValueError('Invalid save application ID')
    # pack_android uses the base application for secondary NUP programs.
    return title[:14].upper() + '00' if int(title[-1], 16) else title.upper()


class _Image(mmap.mmap):
    # nso_syms expects bytes.index. Avoid loading an entire game image in RAM.
    def index(self, needle, start):
        offset = self.find(needle, start)
        if offset < 0:
            raise ValueError('Unterminated module symbol')
        return offset


def mounts(main):
    try:
        with main.open('rb') as stream, _Image(stream.fileno(), 0, access=mmap.ACCESS_READ) as image:
            imports = [name for name, defined, _ in nso_syms.dynsyms(image) if not defined]
    except (AssertionError, KeyError, struct.error, ValueError) as error:
        raise ValueError('Cannot determine save mounts from the main module') from error
    return (any(s.startswith('_ZN2nn2fs13MountSaveData') for s in imports),
            any(s.startswith('_ZN2nn2fs19MountDeviceSaveData') for s in imports))


def _check(path):
    try:
        info = path.lstat()
    except FileNotFoundError:
        return False
    if stat.S_ISLNK(info.st_mode) or getattr(info, 'st_file_attributes', 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT:
        raise ValueError(f'Save migration does not follow links: {path}')
    return True


@contextmanager
def _lock(path):
    """Use the host's exclusive .nx-lock, including during a directory change."""
    name = str(path) + '.nx-lock'
    if os.name == 'nt':
        import ctypes
        kernel = ctypes.WinDLL('kernel32', use_last_error=True)
        create = kernel.CreateFileW
        create.argtypes = [ctypes.c_wchar_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_void_p,
                           ctypes.c_uint32, ctypes.c_uint32, ctypes.c_void_p]
        create.restype = ctypes.c_void_p
        handle = create(name, 0xc0000000, 0, None, 4, 0x00200002, None)  # OPEN_ALWAYS, hidden, no sharing
        if handle == ctypes.c_void_p(-1).value:
            raise OSError(f'Cannot lock save. Close the game and check permissions: {path}')
        try:
            yield
        finally:
            kernel.CloseHandle(ctypes.c_void_p(handle))
    else:
        import fcntl
        with open(name, 'a+b') as lock:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            yield


def _committed(path):
    # Mirror SaveTransaction::recover without changing the source. A former
    # launcher may have recreated an empty directory during publication.
    old = Path(str(path) + '.nx-old')
    if _check(old):
        if not _check(path):
            return old
        if _check(Path(str(path) + '.nx-new')):
            if any(path.iterdir()):
                raise ValueError(f'Ambiguous interrupted save transaction: {path}')
            return old
    return path if _check(path) else None


def _manifest(root):
    files = {}
    def visit(folder):
        for entry in folder.iterdir():
            _check(entry)
            key = entry.relative_to(root).as_posix()
            if entry.is_dir():
                files[key] = None
                visit(entry)
            elif entry.is_file():
                digest = hashlib.sha256()
                with entry.open('rb') as stream:
                    for block in iter(lambda: stream.read(1024 * 1024), b''):
                        digest.update(block)
                files[key] = digest.digest()
            else:
                raise ValueError(f'Unsupported save entry: {entry}')
    visit(root)
    return files


def prepare(settings, work, title, main, host, save_json):
    """Return the actual mount and mode. Never overwrite a different save."""
    with host.open('rb') as stream:
        if 'DM_HORIZON_SAVE_MAIN'.encode('utf-16le') not in stream.read():
            raise ValueError('Select a Windows ARM64 host with Android save folder support in Settings.')
    account_mount, device_mount = mounts(main)
    only = device_mount and not account_mount
    app = application_id(title)
    override = settings.get('save_override')
    target = Path(override) if override else Path(settings['save_root']) / app
    if not target.is_absolute() or not target.name or target.name in ('.', '..'):
        raise ValueError('Choose an absolute game save folder')
    target = Path(os.path.abspath(target))
    if override and settings.get('save_root') and target == Path(settings['save_root']).absolute():
        raise ValueError('Select a game-specific folder or clear the override to use the global folder')
    _check(target)
    state = work / f'windows-save-{app}.json'
    previous = json.loads(state.read_text(encoding='utf-8')) if state.is_file() else None
    legacy = Path(settings.get('save') or work / 'windows-save').absolute()
    if previous:
        source = Path(previous['main'])
        if previous['device_only'] != only:
            raise ValueError('Save mount type changed. Check the game version before continuing.')
        if not source.parent.is_dir():
            raise ValueError(f'Previous save location is unavailable: {source}')
        sources = [source] if only else [source, Path(str(source) + '_device')]
    else:
        if settings.get('save') and legacy != (work / 'windows-save').absolute() and not legacy.is_dir():
            raise ValueError(f'Previous save location is unavailable: {legacy}')
        sources = [legacy / 'account', legacy / 'device']
    targets = [target] if only else [target, Path(str(target) + '_device')]
    if any(p == work.absolute() or p in work.absolute().parents or p == legacy or p in legacy.parents
           or legacy in p.parents for p in targets):
        raise ValueError('Choose a separate save folder outside the enclosing game data directory')
    if sources != targets:
        for src in sources:
            if any(src == dst or src in dst.parents or dst in src.parents for dst in targets):
                raise ValueError('Source and destination save folders overlap')
    target.parent.mkdir(parents=True, exist_ok=True)
    with ExitStack() as stack:
        for path in sorted(set(sources + targets)):
            if path.parent.is_dir():
                stack.enter_context(_lock(path))
        # A cloud restore swaps both committed mounts under the same locks.
        # Finish rollback before even a subsequent offline launch or migration.
        for path in ([sources[0], target] if previous else [target]):
            if _check(Path(str(path) + '.nx-restore')):
                import windows_snapshots
                windows_snapshots.recover(path)
        if previous and _committed(sources[0]) is None:
            raise ValueError(f'Previous save is missing: {sources[0]}')
        if sources != targets:
            if only and not previous:
                account = _committed(sources[0])
                if account and any(account.iterdir()):
                    raise ValueError('Device-only game has an unexpected legacy account save. Check both folders.')
                sources = sources[1:]
            pending = []
            for src, dst in zip(sources, targets):
                origin, current = _committed(src), _committed(dst)
                if not origin or not any(origin.iterdir()):
                    continue
                contents = _manifest(origin)
                if current and any(current.iterdir()):
                    if contents != _manifest(current):
                        raise ValueError(f'Different saves at {origin} and {current}. Both kept. '
                                         'Select an empty destination or back up and move one copy first.')
                    continue
                if current and current != dst:
                    raise ValueError(f'Interrupted destination transaction: {dst}')
                staging = Path(stack.enter_context(tempfile.TemporaryDirectory(dir=dst.parent, prefix='.save-')))
                copy = staging / 'verified'
                shutil.copytree(origin, copy, copy_function=shutil.copy2)
                if _manifest(copy) != contents or any(
                        abs((copy / key).stat().st_mtime_ns - (origin / key).stat().st_mtime_ns) > 2_000_000_000
                        for key, digest in contents.items() if digest is not None):
                    raise ValueError(f'Save copy verification failed: {dst}')
                pending.append((copy, dst))
            for copy, dst in pending:
                if dst.is_dir():
                    dst.rmdir()  # Only an empty placeholder, never a populated directory.
                copy.rename(dst)
                print(f'Copied and verified save to {dst}. Original retained.', flush=True)
        for path in targets if device_mount else targets[:1]:
            if _committed(path) is None:
                path.mkdir()
        if sources != targets or not previous:
            save_json(state, {'main': str(target), 'device_only': only})
    return target, only
