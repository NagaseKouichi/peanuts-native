"""WebDAV save protocol. Local progress is compared with the last shared content."""
from contextlib import ExitStack
import hashlib
import json
import os
from pathlib import Path
import re
import threading
import time
import uuid

import windows_saves as saves
import windows_snapshots as snapshots
from windows_webdav import CompatibilityRequired, Conflict, Offline, SyncError, WebDAV, strong


def safe_error(error):
    return str(error) if isinstance(error, SyncError) else f'Sync failed ({type(error).__name__}). Check settings and save access.'


def describe(record):
    when = time.strftime('%Y-%m-%d %H:%M:%S', time.localtime(record['saved']))
    return f"{when}   {record['device']}   v{record['version']}   {record['size'] / 1048576:.2f} MiB"


class Cloud:
    def __init__(self, cfg, title, version, main, only, state_dir, save_json):
        self.cfg = cfg
        self.title = saves.application_id(title)
        self.version = int(version)
        self.device = cfg.get('device', 'Windows')[:48] or 'Windows'
        self.dav = WebDAV(cfg)
        self.folder = self.dav.folder + '/' + self.title
        self.pointer = self.folder + '/latest.json'
        self.main = Path(main)
        self.paths = [self.main] if only else [self.main, Path(str(self.main) + '_device')]
        scope = json.dumps([cfg['url'], cfg.get('user'), self.folder, str(self.main).casefold()])
        self.local = Path(state_dir) / self.title / hashlib.sha256(scope.encode()).hexdigest()
        if any(self.local.is_relative_to(p) for p in self.paths):
            raise SyncError('Cloud metadata must be outside the game save.')
        self.local.mkdir(parents=True, exist_ok=True)
        self.save_json = save_json
        self.state = self.local / 'shared.json'
        self.keep = max(2, min(50, int(cfg.get('keep', 10))))
        self.verified = False

    def head(self):
        status, tag, body = self.dav.request('GET', self.pointer, allowed=(200, 404))
        if status == 404:
            return [], None
        doc = json.loads(body)
        rows = doc['versions']
        if doc['format'] != 1 or doc['title'] != self.title or not isinstance(rows, list) or not 1 <= len(rows) <= 50:
            raise SyncError('Invalid remote save history.')
        for row in rows:
            if (not re.fullmatch('[0-9a-f]{32}', row['id']) or
                    not all(re.fullmatch('[0-9a-f]{64}', row[k]) for k in ('sha256', 'content')) or
                    not 0 < row['size'] <= snapshots.LIMIT or not 0 <= row['saved'] < 32503680000 or
                    not isinstance(row['version'], int) or not isinstance(row['device'], str) or
                    len(row['device']) > 48 or not row['device'].isprintable()):
                raise SyncError('Invalid remote save metadata.')
        if not strong(tag):
            self.dav.require_compatibility('The save index has no strong ETag.')
        # A server can return the same ETag for different versions.
        return rows, (tag, hashlib.sha256(body).digest())

    def object_path(self, record):
        return self.folder + '/versions/' + record['id'] + '.dmsync'

    def fetch(self, row):
        _, _, body = self.dav.request('GET', self.object_path(row), limit=row['size'])
        if len(body) != row['size'] or hashlib.sha256(body).hexdigest() != row['sha256']:
            raise SyncError('Downloaded snapshot checksum failed.')
        return body

    def publish(self, key, data, saved, rows, tag):
        if not self.verified:
            self.dav.probe()
            self.verified = True
        if tag and not strong(tag[0]):
            self.dav.require_compatibility('The save index has no strong ETag.')
        compatible = self.dav.compatibility
        entry = dict(id=uuid.uuid4().hex, device=self.device, version=self.version, saved=saved,
                     size=len(data), sha256=hashlib.sha256(data).hexdigest(), content=key)
        self.dav.mkdirs(self.folder + '/versions')
        self.dav.put(self.object_path(entry), data, plain=compatible)
        self.fetch(entry)  # Verify stored bytes before advancing the shared pointer.
        versions = [entry, *rows]
        doc = dict(format=1, title=self.title, versions=versions[:self.keep])
        payload = json.dumps(doc).encode()
        if compatible:
            # No atomic compare-and-swap. Keep all immutable objects, including
            # a potentially competing publisher's snapshot, on either failure.
            _, current = self.head()
            if (current and current[1]) != (tag and tag[1]):
                raise Conflict('Cloud index changed before upload. Both snapshots retained. Sync again.')
            self.dav.put(self.pointer, payload, plain=True)
            published, _ = self.head()
            if published != doc['versions']:
                raise Conflict('Concurrent cloud update detected. Both snapshots retained. Sync again.')
            return entry['id']
        try:
            self.dav.put(self.pointer, payload, tag[0] if tag else None)
        except Conflict:
            # A definite precondition failure leaves this unique object unreferenced.
            # Never delete on a timeout: the server may have committed the pointer.
            try:
                self.dav.request('DELETE', self.object_path(entry), allowed=(200, 204, 404))
            except SyncError:
                pass
            raise
        # Only a successful conditional publication can retire old versions.
        for obsolete in versions[self.keep:]:
            if not any(r['id'] == obsolete['id'] for r in versions[:self.keep]):
                try:
                    self.dav.request('DELETE', self.object_path(obsolete), allowed=(200, 204, 404))
                except SyncError:
                    pass

    def backup(self, data):
        if not data:
            return
        path = self.local / f'{time.time_ns()}-{uuid.uuid4().hex}.dmsync'
        with path.open('xb') as fp:
            fp.write(data)
            fp.flush()
            os.fsync(fp.fileno())
        if path.read_bytes() != data:
            raise SyncError('Could not verify local backup.')
        for old in sorted(self.local.glob('*.dmsync'))[:-self.keep]:
            old.unlink()

    def sync(self, action='sync', revision=None, running=False, expected=None, upload_only=False):
        with ExitStack() as locks:
            locks.enter_context(saves._lock(self.local / 'sync'))
            if not running:
                for path in self.paths:
                    locks.enter_context(saves._lock(path))
                snapshots.recover(self.main)
            if not self.main.is_dir():
                raise SyncError('Main save directory is unavailable.')
            key, data, saved = snapshots.pack(self.paths, self.title, self.device)
            previous = json.loads(self.state.read_bytes()) if self.state.exists() else {}
            base = previous.get('content', '')
            unconfirmed = previous.get('compat_revision')
            rows, tag = self.head()
            remote = rows[0]['content'] if rows else ''
            # A competing writer may have won after the verification read.
            # Do not replace this device's progress if its version disappeared.
            lost = unconfirmed and not any(r['id'] == unconfirmed for r in rows)
            if expected is not None and expected != (key, tag and tag[1]):
                raise Conflict('Save changed during confirmation. Sync again.')
            if action == 'sync':
                if key == remote:
                    if not key and base:
                        raise Conflict('Both saves are missing. Check the folders.')
                    if lost:
                        unconfirmed = None
                    action = 'equal'
                elif remote == base and key:
                    action = 'upload'
                elif key == base and remote and not lost:
                    action = 'download'
                else:
                    local_time = time.strftime('%Y-%m-%d %H:%M:%S', time.localtime(saved)) if key else 'empty'
                    other = describe(rows[0]) if rows else 'empty'
                    error = Conflict(f'Local: {local_time}\nWebDAV: {other}\nBoth copies were kept.')
                    error.expected = (key, tag and tag[1])
                    raise error
            if action == 'equal':
                message = 'Up to date.'
            elif action == 'upload':
                if not key:
                    raise SyncError('An empty save cannot be uploaded.')
                if rows and rows[0]['version'] != self.version and expected is None:
                    raise Conflict('Game versions differ. Review the remote history before uploading.')
                unconfirmed = self.publish(key, data, saved, rows, tag)
                message = 'Save uploaded (compatibility mode).' if unconfirmed else 'Save uploaded (strict mode).'
            elif action in ('download', 'restore'):
                if running or upload_only:
                    return 'Cloud update available. Sync before next play.'
                row = next((r for r in rows if revision is None or r['id'] == revision), None)
                if not row:
                    raise SyncError('Requested save version is unavailable.')
                if row['version'] != self.version and action != 'restore':
                    raise Conflict('Game versions differ. Select a compatible version in History.')
                incoming = self.fetch(row)
                _, current = self.head()
                if not current or current[1] != tag[1]:
                    raise Conflict('Remote save changed. Retry.')
                self.backup(data)
                snapshots.restore(self.paths, self.title, incoming, row['content'])
                # An older restored version is a local edit against the current head.
                key = remote
                unconfirmed = None
                message = 'History restored locally.' if action == 'restore' else 'Save downloaded.'
            else:
                raise SyncError('Unknown sync operation.')
            self.save_json(self.state, dict(content=key, synced=int(time.time()), compat_revision=unconfirmed))
            return message


def announce(message):
    print('[cloud] ' + message, flush=True)


def report(error, suffix=''):
    if isinstance(error, CompatibilityRequired):
        print('[cloud-compat] ' + str(error), flush=True)
    announce(safe_error(error) + suffix)


def run_game(cloud, launch):
    """Watch committed directory replacements. Never write to an active mount."""
    cfg = cloud.cfg
    if cfg.get('before', True):
        try:
            announce(cloud.sync())
        except Offline as error:
            announce(f'{error} Playing offline. Will retry.')
        except Exception as error:
            report(error, ' Use Cloud saves to resolve or play offline.')
            return 73
    stop = threading.Event()

    def monitor():
        last = None
        due = earliest = 0
        interval = max(15, int(cfg.get('interval', 60)))
        while not stop.wait(2):
            now = time.monotonic()
            try:
                current = snapshots.stamp(cloud.paths)
                if current != last:
                    last = current
                    due = now + 15
                if due and now >= max(due, earliest):
                    announce(cloud.sync(running=True))
                    due = 0
                    earliest = now + interval
            except Exception as error:
                if now >= earliest:
                    report(error)
                    earliest = now + interval
                due = earliest

    thread = threading.Thread(target=monitor, daemon=True)
    if cfg.get('during', True):
        thread.start()
    try:
        return launch()
    finally:
        stop.set()
        if thread.is_alive():
            thread.join()
        if cfg.get('after', True):
            try:
                announce(cloud.sync(upload_only=True))
            except Exception as error:
                report(error, ' Local save retained. Retry on next sync.')
