"""Two independent clients against a loopback WebDAV test server."""
import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
from pathlib import Path
import sys
import tempfile
import threading
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import windows_cloud as cloud
import windows_library as library
import windows_snapshots as snapshots
from windows_webdav import WebDAV, protect, SyncError, Offline, Conflict, CompatibilityRequired


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def reply(self, status, body=b'', tag=None):
        self.send_response(status)
        if tag:
            self.send_header('ETag', tag)
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_MKCOL(self):
        self.reply(201)

    def do_PUT(self):
        body = self.rfile.read(int(self.headers['Content-Length']))
        files = self.server.files
        if self.server.denied:
            return self.reply(401)
        if self.path.endswith('latest.json'):
            self.server.conditions.append((self.headers.get('If-None-Match'), self.headers.get('If-Match')))
        current = files.get(self.path, (None,))[0]
        if self.path.endswith('latest.json') and self.server.race:
            return self.reply(412)
        if not self.server.unsafe:
            if self.headers.get('If-None-Match') == '*' and current:
                return self.reply(412)
            if self.headers.get('If-Match') and self.headers['If-Match'] != current:
                return self.reply(412)
        files[self.path] = ('"' + hashlib.sha256(body).hexdigest() + '"', body)
        self.reply(201)

    def do_GET(self):
        if self.server.offline:
            return self.reply(503)
        if self.path not in self.server.files:
            return self.reply(404)
        tag, data = self.server.files[self.path]
        self.reply(200, data, None if self.server.no_tags else tag)

    def do_DELETE(self):
        self.server.files.pop(self.path, None)
        self.reply(204)


class SyncTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.server = ThreadingHTTPServer(('127.0.0.1', 0), Handler)
        threading.Thread(target=cls.server.serve_forever, daemon=True).start()

    @classmethod
    def tearDownClass(cls):
        cls.server.shutdown()
        cls.server.server_close()

    def setUp(self):
        self.server.files = {}
        self.server.conditions = []
        self.server.no_tags = self.server.denied = False
        self.server.offline = self.server.unsafe = self.server.race = False
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.cfg = dict(url=f'http://127.0.0.1:{self.server.server_port}/dav/', keep=2, enabled=True,
                        folder='test saves/测试', profile='one', during=False)
        self.title = '0100000000001000'
        self.a, self.b = [self.client(n) for n in ('first', 'second')]
        self.file = self.a.main / 'record'
        self.file.write_bytes(b'first')
        os.utime(self.file, (1600000000, 1600000000))

    def client(self, name):
        main = self.root / name / self.title
        main.mkdir(parents=True, exist_ok=True)
        return cloud.Cloud(dict(self.cfg, device=name), self.title, 1, main, False,
                           main.parent / 'state', library.save_json)

    def test_two_way_history_and_backup(self):
        device = self.a.paths[1]
        device.mkdir()
        (device / '共同').write_bytes(b'shared')
        self.a.sync()
        self.b.sync()
        self.assertEqual((self.b.paths[1] / '共同').read_bytes(), b'shared')
        other = self.b.main / 'record'
        self.assertEqual(other.stat().st_mtime, 1600000000)
        other.write_bytes(b'second')
        self.b.sync()
        self.a.sync()
        self.assertEqual(self.file.read_bytes(), b'second')
        self.assertEqual(len(list(self.a.local.glob('*.dmsync'))), 1)
        rows, _ = self.a.head()
        self.a.sync('restore', rows[-1]['id'])
        self.assertEqual(self.file.read_bytes(), b'first')
        self.a.sync()
        self.assertEqual(len(self.a.head()[0]), 2)
        self.assertEqual(sum(k.endswith('.dmsync') for k in self.server.files), 2)

    def test_conflict_and_stale_confirmation(self):
        self.a.sync()
        self.b.sync()
        self.file.write_bytes(b'local')
        other = self.b.main / 'record'
        other.write_bytes(b'remote')
        self.b.sync()
        with self.assertRaises(Conflict) as failure:
            self.a.sync()
        other.write_bytes(b'newer')
        self.b.sync()
        with self.assertRaises(Conflict):
            self.a.sync('download', expected=failure.exception.expected)
        self.assertEqual(self.file.read_bytes(), b'local')
        self.a.sync('download')
        self.assertEqual(self.file.read_bytes(), b'newer')

    def test_race_and_corruption(self):
        self.a.sync()
        self.file.write_bytes(b'newer')
        self.server.race = True
        with self.assertRaises(Conflict):
            self.a.sync()
        self.server.race = False
        self.b.sync()
        self.assertEqual((self.b.main / 'record').read_bytes(), b'first')
        row = self.a.head()[0][0]
        path = '/dav/' + self.a.object_path(row)
        self.server.files[path] = ('"damaged"', b'x')
        with self.assertRaises(SyncError):
            self.a.sync('download')
        self.assertEqual(self.file.read_bytes(), b'newer')

    def test_unsupported_server(self):
        self.server.unsafe = True
        with self.assertRaisesRegex(CompatibilityRequired, 'If-None-Match'):
            self.a.sync()
        self.assertFalse(self.server.files)

    def test_approved_fallback_still_prefers_strict(self):
        self.cfg['allow_compatibility'] = True
        client = self.client('first')
        self.assertIn('strict mode', client.sync())
        self.assertEqual(self.server.conditions, [('*', None)])
        self.file.write_bytes(b'updated')
        client.sync()
        self.assertIsNotNone(self.server.conditions[-1][1])

    def test_compatibility_roundtrip_and_upgrade(self):
        self.server.unsafe = True
        self.cfg['allow_compatibility'] = True
        a, b = self.client('first'), self.client('second')
        self.assertIn('compatibility mode', a.sync())
        b.sync()
        (b.main / 'record').write_bytes(b'other')
        b.sync()
        a.sync()
        self.assertEqual(self.file.read_bytes(), b'other')
        self.assertEqual(self.server.conditions, [(None, None), (None, None)])
        self.server.unsafe = False
        self.file.write_bytes(b'next')
        self.assertIn('strict mode', self.client('first').sync())

    def test_missing_tags_and_late_competing_writer(self):
        self.server.no_tags = True
        with self.assertRaises(CompatibilityRequired):
            self.a.sync()
        self.cfg['allow_compatibility'] = True
        a = self.client('first')
        a.sync()
        path = '/dav/' + a.pointer
        earlier = self.server.files[path]
        self.file.write_bytes(b'latest')
        a.sync()
        self.server.files[path] = earlier
        with self.assertRaises(Conflict):
            a.sync()
        self.assertEqual(self.file.read_bytes(), b'latest')

    def test_compatibility_rechecks_before_and_after_publication(self):
        self.server.unsafe = True
        self.cfg['allow_compatibility'] = True
        a = self.client('first')
        a.sync()
        old = a.state.read_bytes()
        self.file.write_bytes(b'latest')
        rows, tag = a.head()
        with patch.object(a, 'head', side_effect=[(rows, tag), ([], None)]):
            with self.assertRaisesRegex(Conflict, 'before upload'):
                a.sync()
        self.assertEqual(len(self.server.conditions), 1)
        with patch.object(a, 'head', return_value=(rows, tag)):
            with self.assertRaisesRegex(Conflict, 'Concurrent'):
                a.sync()
        self.assertEqual(len(self.server.conditions), 2)
        self.assertEqual(a.state.read_bytes(), old)
        self.assertEqual(sum(k.endswith('.dmsync') for k in self.server.files), 3)

    def test_authentication_failure_never_offers_compatibility(self):
        self.server.denied = True
        with self.assertRaisesRegex(SyncError, '401') as failure:
            self.a.sync()
        self.assertNotIsInstance(failure.exception, CompatibilityRequired)
        self.assertFalse(self.server.files)

    def test_never_download_while_running(self):
        self.a.sync()
        self.b.sync(running=True)
        self.assertFalse((self.b.main / 'record').exists())
        self.b.sync()
        self.assertTrue((self.b.main / 'record').exists())

    def test_offline_then_retry_and_exit_code(self):
        self.server.offline = True
        with self.assertRaises(Offline):
            self.a.sync()
        self.assertEqual(cloud.run_game(self.a, lambda: 42), 42)
        self.server.offline = False
        self.assertEqual(cloud.run_game(self.a, lambda: self.file.write_bytes(b'after') and 0), 0)
        self.b.sync()
        self.assertEqual((self.b.main / 'record').read_bytes(), b'after')

    def test_exit_never_replaces_progress_and_startup_conflict_blocks(self):
        self.a.sync()
        self.b.cfg['before'] = False
        self.assertEqual(cloud.run_game(self.b, lambda: 42), 42)
        self.assertFalse((self.b.main / 'record').exists())
        (self.b.main / 'record').write_bytes(b'other')
        self.b.cfg['before'] = True
        self.assertEqual(cloud.run_game(self.b, lambda: self.fail('unresolved conflict')), 73)

    def test_interrupted_two_mount_restore(self):
        main, device = self.a.paths
        device.mkdir()
        (device / 'slot').write_bytes(b'world')
        journal = snapshots.journal_path(main)
        journal.mkdir()
        (journal / 'pending').touch()
        main.rename(journal / 'old0')
        main.mkdir()
        self.file.write_bytes(b'incomplete')
        device.rename(journal / 'old1')
        snapshots.recover(main)
        self.assertEqual(self.file.read_bytes(), b'first')
        self.assertEqual((device / 'slot').read_bytes(), b'world')
        self.assertFalse(journal.exists())

    def test_reject_incomplete_commit_and_bad_header(self):
        work = Path(str(self.a.main) + '.nx-work')
        work.mkdir()
        (work / 'tmp').write_bytes(b'unpublished')
        key, data, _ = snapshots.pack(self.a.paths, self.title, 'test')
        self.assertNotIn(b'unpublished', data)
        with self.assertRaises(SyncError):
            snapshots.unpack(data, '0100000000002000', key, self.root, 2)
        Path(str(self.a.main) + '.nx-new').mkdir()
        with self.assertRaises(SyncError):
            self.a.sync(running=True)
        self.assertFalse(self.server.files)

    def test_empty_and_different_version(self):
        self.a.sync()
        self.b.version = 2
        with self.assertRaises(Conflict):
            self.b.sync()
        with self.assertRaises(SyncError):
            self.b.sync('upload')

    def test_restore_rolls_back_both(self):
        self.a.sync()
        self.b.sync()
        self.file.write_bytes(b'updated')
        self.a.sync()
        original = Path.rename
        def fail(src, dst):
            if src.name == 'save' and dst == self.b.main:
                raise OSError('simulated failure')
            return original(src, dst)
        with patch.object(Path, 'rename', fail), self.assertRaises(OSError):
            self.b.sync()
        self.assertEqual((self.b.main / 'record').read_bytes(), b'first')

    def test_webdav_transport(self):
        for url in ('http://nas.local:5005/dav/', 'http://192.0.2.1:8080/', 'http://[2001:db8::1]/'):
            self.assertIsNone(WebDAV(dict(url=url)).context)
        self.assertTrue(WebDAV(dict(url='https://example.org/dav/')).context.check_hostname)

    def test_reject_paths_and_unsafe_urls(self):
        for name in ('save/../file', 'save/C:evil', 'save/CON', 'save/x\\y', 'save/a.', 'other/slot'):
            with self.assertRaises(SyncError):
                snapshots.validate(name)
        for url in ('ftp://example.org/', 'http://user:pass@example.org/', 'https://user:pass@example.org/',
                    'https://example.org/?token=abc'):
            with self.assertRaises(SyncError):
                WebDAV(dict(url=url))

    @unittest.skipUnless(os.name == 'nt', 'Windows DPAPI')
    def test_user_credentials(self):
        secret = protect('test-only')
        self.assertNotIn('test-only', secret)
        self.assertEqual(protect(secret, decrypt=True), 'test-only')
