"""Check Windows launcher preparation without a game or graphics device."""
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'scripts'))
import windows_library as library
from translate_windows_shaders import read_only_storage_hlsl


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

    def launch(self, version, enabled, cache=None, dxil_override=None, **overrides):
        settings = dict(version=version, shaders='shaders', source='sample')
        build = dict(key=library.build_key(settings), directory='test',
                     id='0100000000000000', modules=['main'], dlc_count=0)
        (self.work / 'windows-build.json').write_text(json.dumps(build), encoding='utf-8')
        settings['realtime'] = enabled
        if dxil_override is not None:
            settings['dxil_override'] = str(dxil_override)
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

    def test_dxil_override_applies_to_a_prepared_game(self):
        prepared = self.work / 'windows-builds' / 'test' / 'dxil'
        prepared.mkdir(parents=True)
        alternative = self.work / 'alternative'
        alternative.mkdir()
        self.assertEqual(Path(self.launch(1, False)['DM_HORIZON_DXIL']), prepared)
        with self.assertRaisesRegex(ValueError, 'dxil.tsv'):
            self.launch(1, False, dxil_override=alternative)
        (alternative / 'dxil.tsv').touch()
        self.assertEqual(Path(self.launch(1, False, dxil_override=alternative)['DM_HORIZON_DXIL']), alternative)

    def test_read_only_dxil_preserves_the_register_and_rejects_writes(self):
        declaration = 'RWByteAddressBuffer fp_s0 : register(u266, space0);\n'
        load = 'uint a = fp_s0.Load(0);'
        self.assertEqual(read_only_storage_hlsl(declaration + load),
                         'ByteAddressBuffer fp_s0 : register(t266, space0);\n' + load)
        self.assertIsNone(read_only_storage_hlsl(declaration + 'fp_s0.Store(0, 5);'))
        self.assertIsNone(read_only_storage_hlsl(declaration + 'helper(fp_s0);'))
        self.assertIsNone(read_only_storage_hlsl(
            declaration + 'Texture2D<float4> tex : register(t266, space0);\n' + load))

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

    def test_launch_forwards_direct_engine_frame_limit(self):
        path = self.work / 'game.tsv'
        engine_limit = '0123456789abcdef0123456789abcdef,extra_vsyncs_u8,@0x1100,1,0,Engine governor'
        with path.open('a', encoding='utf-8') as file:
            file.write('fps_target\t60\n')
            file.write('fps_lock\t' + engine_limit.replace(',', '\t') + '\n')
        self.profile = library.game.Game(self.work)

        env = self.launch(1, False)

        self.assertEqual(env['DM_FPS_LOCK_ROWS'], engine_limit)
        self.assertEqual(env['DM_FPS_TARGET'], '60')
        self.assertNotIn('DM_HORIZON_FPS_PLAN', env)
        self.assertEqual(self.launch(1, False, DM_FPS_TARGET='0')['DM_FPS_TARGET'], '0')

    def test_pipelined_graphics_preset_uses_the_guest_clock(self):
        with (self.work / 'game.tsv').open('a', encoding='utf-8') as file:
            file.write('windows_d3d12_preset\tv1\tpipelined\n')
            file.write('windows_d3d12_preset\tv1\tasync_game\n')
        self.profile = library.game.Game(self.work)

        env = self.launch(1, False, DM_D3D12_EARLY_SUBMIT='0')
        self.assertEqual(env['DM_D3D12_EARLY_SUBMIT'], '0')
        self.assertEqual(env['DM_D3D12_STARTUP_PIPELINES'], '1')
        self.assertEqual(env['DM_D3D12_ASYNC_GAME'], '1')
        self.assertEqual(self.launch(1, False, DM_D3D12_ASYNC_GAME='0')['DM_D3D12_ASYNC_GAME'], '0')
        self.assertNotIn('DM_D3D12_ASYNC_GAME', self.launch(0, False))
        self.assertEqual(env['DM_D3D12_RETIRE_UPLOADS'], '2')
        self.assertEqual(self.launch(1, False, DM_D3D12_RETIRE_UPLOADS='1')['DM_D3D12_RETIRE_UPLOADS'], '1')
        self.assertEqual(env['DM_D3D12_POOL_SAMPLED_SLICES'], '1')
        self.assertEqual(self.launch(1, False, DM_D3D12_POOL_SAMPLED_SLICES='0')['DM_D3D12_POOL_SAMPLED_SLICES'], '0')
        self.assertIn('DM_D3D12_PIPELINE_CACHE_FILE', env)
        self.assertNotIn('DM_HORIZON_FPS_PLAN', env)
        self.assertNotIn('DM_D3D12_STARTUP_PIPELINES', self.launch(0, False))

    def test_versioned_mutex_spin_can_be_overridden(self):
        with (self.work / 'game.tsv').open('a', encoding='utf-8') as file:
            file.write('windows_mutex_spin_us\tv1\t32\n')
        self.profile = library.game.Game(self.work)

        self.assertEqual(self.launch(1, False)['DM_HORIZON_MUTEX_SPIN_US'], '32')
        self.assertEqual(self.launch(1, False, DM_HORIZON_MUTEX_SPIN_US='0')['DM_HORIZON_MUTEX_SPIN_US'], '0')
        self.assertNotIn('DM_HORIZON_MUTEX_SPIN_US', self.launch(0, False))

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
