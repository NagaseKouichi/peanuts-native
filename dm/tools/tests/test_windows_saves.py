"""Cross-platform save layout and copy-on-first-use tests with synthetic files."""
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import windows_library as library
import windows_saves as saves


class SaveLayout(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.work = self.root / 'work'
        self.old = self.work / 'windows-save'
        self.work.mkdir()
        self.app = '0100000000001000'
        self.host = self.root / 'host.exe'
        self.host.write_bytes('DM_HORIZON_SAVE_MAIN'.encode('utf-16le'))
        self.settings = {'save_root': str(self.root / 'saves')}
        self.target = self.root / 'saves' / self.app

    def launch(self, mounts=(True, False), title=None):
        with patch.object(saves, 'mounts', return_value=mounts):
            return saves.prepare(self.settings, self.work, title or self.app, None, self.host, library.save_json)

    def seed(self, name, data=b'old'):
        folder = self.old / name
        folder.mkdir(parents=True)
        path = folder / 'slot'
        path.write_bytes(data)
        os.utime(path, (1600000000, 1600000000))
        return path

    def test_default_and_secondary_program(self):
        self.assertEqual(self.launch(title=self.app[:-1] + '3'), (self.target, False))
        self.assertTrue(self.target.is_dir())
        self.assertFalse(Path(str(self.target) + '_device').exists())
        self.assertEqual(self.launch(), (self.target, False))

    def test_verified_copy_and_change_global_root(self):
        old = self.seed('account')
        self.seed('account.nx-work', b'uncommitted')
        self.seed('cache-0', b'cache')
        first, _ = self.launch()
        self.assertEqual((first / 'slot').stat().st_mtime_ns, old.stat().st_mtime_ns)
        (first / 'slot').write_bytes(b'new')
        self.launch()
        self.settings['save_root'] = str(self.root / 'new')
        dest, _ = self.launch()
        self.assertEqual((dest / 'slot').read_bytes(), b'new')
        self.assertEqual(old.read_bytes(), b'old')
        self.assertEqual((first / 'slot').read_bytes(), b'new')

    def test_dual_and_override(self):
        self.seed('account', b'player')
        self.seed('device', b'shared')
        self.settings['save_override'] = str(self.root / 'custom')
        self.launch((True, True))
        self.assertEqual((self.root / 'custom/slot').read_bytes(), b'player')
        self.assertEqual((self.root / 'custom_device/slot').read_bytes(), b'shared')

    def test_device_only_recovers_previous_commit(self):
        self.seed('device.nx-old')
        self.seed('device.nx-new', b'not published')
        (self.old / 'device').mkdir()
        path, only = self.launch((False, True))
        self.assertTrue(only)
        self.assertEqual((path / 'slot').read_bytes(), b'old')
        self.assertFalse(Path(str(path) + '_device').exists())

    def test_conflict_does_not_publish_either_mount(self):
        self.seed('account')
        self.seed('device')
        existing = Path(str(self.target) + '_device')
        existing.mkdir(parents=True)
        (existing / 'slot').write_bytes(b'other')
        with self.assertRaisesRegex(ValueError, 'Different saves'):
            self.launch((True, True))
        self.assertFalse(self.target.exists())
        self.assertEqual((existing / 'slot').read_bytes(), b'other')

    def test_missing_active_save_does_not_reimport(self):
        self.seed('account')
        self.launch()
        self.target.rename(self.root / 'moved')
        with self.assertRaisesRegex(ValueError, 'missing'):
            self.launch()
        self.assertFalse(self.target.exists())

    def test_old_host_and_busy_save(self):
        self.seed('account')
        with saves._lock(self.old / 'account'):
            with self.assertRaises(OSError):
                self.launch()
        self.host.write_bytes(b'old')
        with self.assertRaisesRegex(ValueError, 'host'):
            self.launch()
        self.assertFalse(self.target.exists())

    def test_nested_override_rejected(self):
        self.seed('account')
        self.settings['save_override'] = str(self.old / 'account/inside')
        with self.assertRaises(ValueError):
            self.launch()
        self.assertFalse((self.old / 'account/inside').exists())

    def test_launcher_forwards_paths_without_rebuild(self):
        settings = dict(self.settings, source='source', shaders='shaders', version=0)
        profile = self.work / 'game.tsv'
        profile.write_text('mem_alias\t0x10000000\nmem_reserve\t0x80000000\n', encoding='utf-8')
        library.save_json(self.work / 'windows-build.json', dict(
            key=library.build_key(settings), directory='test', id=self.app, modules=['main'], dlc_count=0))
        with patch.object(library.game, 'load', return_value=library.game.Game(self.work)), \
                patch.object(saves, 'mounts', return_value=(True, False)), \
                patch.dict(os.environ, {'DM_HORIZON_DEVICE_ONLY': '1'}, clear=True):
            _, env = library.launch_spec(settings, self.work, self.host)
            self.assertEqual(Path(env['DM_HORIZON_SAVE_MAIN']), self.target)
            self.assertEqual(env['DM_HORIZON_DEVICE_ONLY'], '0')
            self.assertTrue(Path(env['DM_HORIZON_SAVE']).is_dir())
            settings['save_override'] = str(self.root / 'individual')
            _, env = library.launch_spec(settings, self.work, self.host)
            self.assertEqual(Path(env['DM_HORIZON_SAVE_MAIN']), self.root / 'individual')

    def test_legacy_custom_folder_is_used_once(self):
        self.old = self.root / 'original'
        self.settings['save'] = str(self.old)
        self.seed('account')
        self.launch()
        self.old.rename(self.root / 'archived')
        self.launch()
        self.assertEqual((self.target / 'slot').read_bytes(), b'old')
