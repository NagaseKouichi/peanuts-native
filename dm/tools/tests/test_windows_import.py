"""Exercise container input, firmware caching and the first Play preflight."""

import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import windows_import
import windows_library


class WindowsImport(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)

    def file(self, name, contents=b'data'):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(contents)
        return path

    def test_combined_title_metadata(self):
        paths = [self.file('base.XCI'), self.file('update.nsz'), self.file('dlc.NSP')]
        rows = ('0100000000010000\t0100000000010000\t0\t0\n'
                '0100000000010800\t0100000000010000\t1\t65536\n'
                '0100000000011001\t0100000000010000\t2\t0\n')
        with patch.object(windows_import, 'run_importer', return_value=rows) as run:
            self.assertEqual(windows_import.archive_info(paths, {}), ('0100000000010000', [65536], 1))
            run.assert_called_once_with({}, None, 'probe-tsv', *paths, capture=True)
            run.return_value = rows.replace('0100000000010000\t2', '0100000000020000\t2')
            with self.assertRaisesRegex(ValueError, 'another game'):
                windows_import.archive_info(paths, {})

    def test_archive_cache_is_published_only_after_validation(self):
        paths = [self.file('base.xcz')]
        identities = [windows_import.file_identity(p) for p in paths]
        title = '0100000000010000'
        work = self.root / 'work'

        def run(_config, _host, command, keep, output, selected_title, *archives):
            self.assertEqual((command, keep, selected_title, list(archives)), ('nup', '--keep-base', title, paths))
            output.write_bytes(b'nup')

        def validate(output):
            self.assertEqual(output.read_bytes(), b'nup')

        def reject(_output):
            raise ValueError('invalid package')

        with patch.object(windows_import, 'run_importer', side_effect=run) as importer:
            with self.assertRaisesRegex(ValueError, 'invalid'):
                windows_import.package_archives(paths, identities, title, work, {}, None, reject)
            self.assertEqual(list((work / 'windows-imports').iterdir()), [])
            first = windows_import.package_archives(paths, identities, title, work, {}, None, validate)
            self.assertEqual(windows_import.package_archives(paths, identities, title, work, {}, None, validate), first)
            paths[0].write_bytes(b'changed archive')
            changed = [windows_import.file_identity(p) for p in paths]
            self.assertNotEqual(windows_import.package_archives(paths, changed, title, work, {}, None, validate), first)
            self.assertEqual(importer.call_count, 3)

    def test_firmware_font_cache_requires_both_fonts(self):
        source = self.file('firmware.zip')
        config = {'firmware': str(source)}

        def run(_console, _host, command, selected, fonts):
            self.assertEqual((command, selected), ('fonts', source))
            fonts.mkdir()
            (fonts / 'standard.ttf').touch()
            (fonts / 'nintendo_ext.ttf').touch()

        with patch.object(windows_import, 'run_importer', side_effect=run) as importer:
            fonts = windows_import.firmware_fonts(config, self.root)
            self.assertEqual(windows_import.firmware_fonts(config, self.root), fonts)
            importer.assert_called_once()
            source.write_bytes(b'updated firmware')
            self.assertNotEqual(windows_import.firmware_fonts(config, self.root), fonts)

    def test_first_play_waits_for_dxil_and_reuses_it(self):
        host = self.file('host.exe')
        source = self.file('base.xci')
        settings = {'source': str(source), 'version': 0, 'archives': [str(source)]}
        work = self.root
        calls = []

        def prepare(game, _work, _console, _host):
            calls.append('prepare')
            self.file('windows-builds/ready/romfs.bin')
            self.file('windows-builds/ready/nso/main.patched.bin')
            self.file('windows-builds/ready/nso/main.fixups.tsv')
            self.file('windows-builds/ready/dxil/dxil.tsv')
            build = dict(key=windows_library.build_key(game), directory='ready', modules=['main'])
            self.file('windows-build.json', json.dumps(build).encode())

        def start(*args, **kwargs):
            calls.append('play')
            return SimpleNamespace(returncode=0)

        with patch.object(windows_library, 'prepare', side_effect=prepare), \
                patch.object(windows_library, 'launch_spec', return_value=(['host'], {})), \
                patch.object(windows_library.subprocess, 'run', side_effect=start):
            self.assertEqual(windows_library.launch(settings, work, host), 0)
            self.assertEqual(windows_library.launch(settings, work, host), 0)
            source.write_bytes(b'another input')
            self.assertEqual(windows_library.launch(settings, work, host), 0)
            (work / 'windows-builds/ready/dxil/dxil.tsv').unlink()
            self.assertEqual(windows_library.launch(settings, work, host), 0)
        self.assertEqual(calls, ['prepare', 'play', 'play', 'prepare', 'play', 'prepare', 'play'])

    def test_failed_preparation_does_not_start_host(self):
        host = self.file('host.exe')
        with patch.object(windows_library, 'prepare', side_effect=ValueError('shader compilation failed')), \
                patch.object(windows_library, 'launch_spec') as launch:
            with self.assertRaisesRegex(ValueError, 'shader compilation failed'):
                windows_library.launch({}, self.root, host)
            launch.assert_not_called()


if __name__ == '__main__':
    unittest.main()
