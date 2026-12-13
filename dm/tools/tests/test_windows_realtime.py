"""Check Windows launcher preparation without a game or graphics device."""
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import windows_library as library


class RealtimePreset(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.work = Path(tmp.name)
        self.host = self.work / 'host.exe'
        self.host.touch()
        (self.work / 'game.tsv').write_text(
            'mem_alias\t0x10000000\nmem_reserve\t0x80000000\n'
            'build\tv0\t1.0\tmain=old\nbuild\tv1\t1.1\tmain=current\n'
            'fps_plan\tcurrent\tclock\t-\t1\n'
            'fps_memory\tcurrent\ttime_step_pair_f32\t%0x0\t1\t60:0.066666667\n',
            encoding='utf-8')
        self.profile = library.game.Game(self.work)

    def launch(self, version, enabled, cache=None, **overrides):
        settings = dict(version=version, shaders='shaders', source='sample')
        build = dict(key=library.build_key(settings), directory='test',
                     id='0100000000000000', modules=['main'], dlc_count=0)
        (self.work / 'windows-build.json').write_text(json.dumps(build), encoding='utf-8')
        settings['realtime'] = enabled
        if cache is not None:
            settings['pipeline_cache'] = str(cache)
        with patch.object(library.game, 'load', return_value=self.profile), \
                patch.dict(os.environ, overrides, clear=True):
            _, env = library.launch_spec(settings, self.work, self.host)
            self.assertNotIn('DM_HORIZON_FPS_PLAN', os.environ)
            return env

    def test_enabled_for_matching_clock(self):
        env = self.launch(1, True)
        self.assertEqual(env['DM_HORIZON_FPS_PLAN'], 'current,clock,-,1')
        self.assertIn('time_step_pair_f32', env['DM_HORIZON_FPS_MEMORY'])
        self.assertEqual(env['DM_HORIZON_WORKER_SPARE'], '1')
        self.assertEqual(env['DM_HORIZON_WORKER_POOL'], '1')
        self.assertEqual(env['DM_D3D12_PLACE_TARGETS'], '2')
        self.assertEqual(env['DM_D3D12_SCAN_PIPELINES'], '1')
        self.assertEqual(env['DM_D3D12_PREFETCH_COMPUTE'], '1')
        self.assertEqual(env['DM_D3D12_POOL_STORAGE'], '1')
        self.assertEqual(env['DM_D3D12_POOL_TEXTURE_UPLOADS'], '1')
        self.assertEqual(env['DM_D3D12_INDEPENDENT_PREFETCH'], '1')
        self.assertEqual(env['DM_D3D12_ASTC_REFILL'], '1')
        self.assertEqual(env['DM_D3D12_PLACE_SAMPLED'], '1')
        self.assertEqual(env['DM_D3D12_BLOCK_SPARE'], '1')
        self.assertEqual(env['DM_D3D12_BLOCK_WINDOW'], '1')
        self.assertEqual(env['DM_D3D12_WARM_DECODERS'], '1')
        self.assertEqual(env['DM_D3D12_SMALL_ASTC'], '1')
        self.assertEqual(env['DM_D3D12_HISTORY_HELPERS'], '1')
        self.assertEqual(env['DM_D3D12_STARTUP_PIPELINES'], '1')
        self.assertEqual(env['DM_D3D12_PREDICT_GRAPHICS'], '1')
        self.assertEqual(env['DM_D3D12_BURST_SUBMIT'], '1')
        self.assertEqual(env['DM_D3D12_ASTC_HELPERS'], '3')
        self.assertEqual(env['DM_D3D12_SPACE_SUBMITS'], '1')
        self.assertEqual(env['DM_D3D12_PREFETCH_ARRAY_COPIES'], '3')
        self.assertEqual(env['DM_D3D12_RETAIN_FEEDBACK'], '1')
        self.assertEqual(env['DM_D3D12_RETAIN_PACKED'], '1')
        self.assertEqual(env['DM_HORIZON_WRITE_WATCH'], '1')
        self.assertEqual(Path(env['DM_D3D12_PIPELINE_CACHE_FILE']).parent, self.work)
        self.assertNotIn('DM_HORIZON_TIMING', env)

    def test_per_game_pipeline_cache(self):
        cache = self.work / 'alternate.bin'
        override = self.work / 'manual.bin'
        key = 'DM_D3D12_PIPELINE_CACHE_FILE'
        self.assertEqual(self.launch(1, True, cache)[key], str(cache))
        self.assertEqual(self.launch(1, True, cache, **{key: str(override)})[key], str(override))
        self.assertNotIn(key, self.launch(1, False, cache))
        self.assertEqual(self.launch(1, True, '')[key], str(self.work / 'windows-pipeline-library-v2.bin'))

    def test_disabled_or_unreviewed(self):
        for version, enabled in [(1, False), (0, True), (2, True)]:
            env = self.launch(version, enabled)
            self.assertNotIn('DM_HORIZON_FPS_PLAN', env)
            self.assertFalse(library.REALTIME_DEFAULTS.keys() & env.keys())

    def test_launch_preserves_interrupted_save_for_host_recovery(self):
        root = self.work / 'windows-save'
        previous = root / 'account.nx-old'
        previous.mkdir(parents=True)
        (previous / 'current.bin').write_bytes(b'committed')

        env = self.launch(1, False)

        self.assertEqual(Path(env['DM_HORIZON_SAVE']), root)
        self.assertFalse((root / 'account').exists())
        self.assertEqual((previous / 'current.bin').read_bytes(), b'committed')
        self.assertTrue((root / 'device').is_dir())

    def test_explicit_overrides_win(self):
        env = self.launch(1, True, DM_HORIZON_WORKER_POOL='0',
                          DM_D3D12_RETAIN_FEEDBACK='0', DM_D3D12_PREFETCH_ASTC='2',
                          DM_D3D12_RETAIN_PACKED='0',
                          DM_D3D12_PLACE_TARGETS='1', DM_D3D12_SCAN_PIPELINES='0',
                          DM_D3D12_POOL_STORAGE='0',
                          DM_D3D12_POOL_TEXTURE_UPLOADS='0',
                          DM_D3D12_INDEPENDENT_PREFETCH='0',
                          DM_D3D12_PLACE_SAMPLED='0',
                          DM_D3D12_ASTC_REFILL='0', DM_D3D12_BLOCK_SPARE='0',
                          DM_D3D12_BLOCK_WINDOW='0',
                          DM_D3D12_WARM_DECODERS='0', DM_D3D12_SMALL_ASTC='0',
                          DM_D3D12_HISTORY_HELPERS='0', DM_D3D12_STARTUP_PIPELINES='0',
                          DM_D3D12_PREDICT_GRAPHICS='0', DM_D3D12_BURST_SUBMIT='0',
                          DM_D3D12_ASTC_HELPERS='0',
                          DM_D3D12_SPACE_SUBMITS='0',
                          DM_D3D12_PREFETCH_COMPUTE='0', DM_D3D12_PREFETCH_ARRAY_COPIES='1')
        self.assertEqual(env['DM_D3D12_PREFETCH_ARRAY_COPIES'], '1')
        self.assertEqual(env['DM_D3D12_SCAN_PIPELINES'], '0')
        self.assertEqual(env['DM_D3D12_PREFETCH_COMPUTE'], '0')
        self.assertEqual(env['DM_D3D12_POOL_STORAGE'], '0')
        self.assertEqual(env['DM_D3D12_POOL_TEXTURE_UPLOADS'], '0')
        self.assertEqual(env['DM_D3D12_INDEPENDENT_PREFETCH'], '0')
        self.assertEqual(env['DM_D3D12_ASTC_REFILL'], '0')
        self.assertEqual(env['DM_D3D12_PLACE_SAMPLED'], '0')
        self.assertEqual(env['DM_D3D12_BLOCK_SPARE'], '0')
        self.assertEqual(env['DM_D3D12_BLOCK_WINDOW'], '0')
        self.assertEqual(env['DM_D3D12_WARM_DECODERS'], '0')
        self.assertEqual(env['DM_D3D12_SMALL_ASTC'], '0')
        self.assertEqual(env['DM_D3D12_HISTORY_HELPERS'], '0')
        self.assertEqual(env['DM_D3D12_STARTUP_PIPELINES'], '0')
        self.assertEqual(env['DM_D3D12_PREDICT_GRAPHICS'], '0')
        self.assertEqual(env['DM_D3D12_BURST_SUBMIT'], '0')
        self.assertEqual(env['DM_D3D12_ASTC_HELPERS'], '0')
        self.assertEqual(env['DM_D3D12_SPACE_SUBMITS'], '0')
        self.assertEqual(env['DM_D3D12_PLACE_TARGETS'], '1')
        self.assertEqual(env['DM_HORIZON_WORKER_POOL'], '0')
        self.assertEqual(env['DM_D3D12_RETAIN_FEEDBACK'], '0')
        self.assertEqual(env['DM_D3D12_RETAIN_PACKED'], '0')
        self.assertEqual(env['DM_D3D12_PREFETCH_ASTC'], '2')


if __name__ == '__main__':
    unittest.main()
