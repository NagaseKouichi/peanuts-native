"""Check Windows launcher preparation without a game or graphics device."""
import hashlib
import json
import os
import queue
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'scripts'))
import windows_library as library
from translate_windows_shaders import (affine_instances_hlsl, dimensions_only_hlsl, gather_extents_hlsl,
                                       integer_filter_hlsl, integer_layers_hlsl, integer_mask_hlsl,
                                       read_only_storage_hlsl, small_constant_binding, small_constant_bindings, unit_point_size,
                                       feedback_tiles_hlsl, projected_position_hlsl, wave_counters_hlsl, wave_depth_max_hlsl)


class WindowsFrameGeneration(unittest.TestCase):
    def test_disabled_clears_inherited_settings(self):
        import windows_lsfg
        env = {'DM_LSFG_MULT': '4', 'DM_LSFG_PATH': 'old', 'OTHER': 'keep'}
        windows_lsfg.configure(env, {}, None, None)
        self.assertEqual(env, {'OTHER': 'keep'})

    def test_selected_options_and_cache(self):
        import windows_lsfg
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            dll = root / 'test.dll'
            dll.write_bytes(b'fixture')
            cache = root / 'lsfg-dxil' / ('v1-' + hashlib.sha256(dll.read_bytes()).hexdigest())
            cache.mkdir(parents=True)
            for i in windows_lsfg.SHADERS:
                (cache / f'{i}.dxil').write_bytes(b'DXBC')
            env = {}
            game = dict(frame_generation='LSFG', lsfg_dll=str(dll), lsfg_mult=4,
                        lsfg_target=90, lsfg_flow=75, lsfg_dynamic=False)
            windows_lsfg.configure(env, game, root, root / 'host.exe')
            self.assertEqual(env, dict(DM_LSFG_MULT='4', DM_LSFG_FLOW='75', DM_LSFG_DYNAMIC='0',
                                       DM_LSFG_TARGET='90', DM_LSFG_PATH=str(cache.resolve())))
            (cache / '256.dxil').unlink()
            with self.assertRaisesRegex(ValueError, 'lsfg-extract'):
                windows_lsfg.configure(env, game, root, root / 'host.exe')

    @patch.object(library, 'hexagon_available', return_value=True)
    def test_hvx_uses_local_module_without_dll(self, available):
        import windows_lsfg
        env = {'DM_LSFG_PATH': 'old'}
        game = dict(frame_generation='Hexagon HVX (experimental)')
        host = Path('host.exe')
        windows_lsfg.configure(env, game, None, host)
        self.assertEqual(env['DM_LSFG_HVX'], '1')
        self.assertNotIn('DM_LSFG_PATH', env)
        self.assertEqual(env['ADSP_LIBRARY_PATH'], str(host.resolve().parent))
        with self.assertRaisesRegex(ValueError, 'GPU upscaler'):
            windows_lsfg.configure(env, dict(game, upscaler='hexagon'), None, host)
        available.return_value = False
        with self.assertRaisesRegex(ValueError, 'FastRPC'):
            windows_lsfg.configure(env, game, None, host)

    def test_bad_options_and_missing_dll(self):
        import windows_lsfg
        for key, value in [('mult', 5), ('flow', 10), ('target', -1)]:
            with self.assertRaisesRegex(ValueError, 'Invalid LSFG'):
                windows_lsfg.configure({}, {'frame_generation': 'LSFG', 'lsfg_' + key: value}, None, None)
        with self.assertRaisesRegex(ValueError, 'Lossless.dll'):
            windows_lsfg.configure({}, {'frame_generation': 'LSFG'}, None, None)


class ConstantView(unittest.TestCase):
    def test_affine_instances_require_certified_static_rows(self):
        source = ('cbuffer vp_c7 : register(b1, space0)\n{\n'
                  '    float4 vp_c7_1_m0[4096] : packoffset(c0);\n};\n'
                  'void vert_main() { float4 p = vp_c7_1_m0[0]+vp_c7_1_m0[1]+vp_c7_1_m0[2]; }\n'
                  'void main(SPIRV_Cross_Input stage_input) {\n    vert_main();\n}')
        digest = hashlib.sha256(source.encode()).hexdigest()
        result = affine_instances_hlsl(source, digest)
        self.assertIn('uint inst : SV_InstanceID', result)
        self.assertIn('vert_main(inst);', result)
        self.assertEqual(result.count('[inst*3+'), 3)
        self.assertIsNone(affine_instances_hlsl(source + '\n', digest))
        for extra in ('vp_c7_1_m0[3]', 'vp_c7_1_m0[i]', 'SV_InstanceID'):
            changed = source + extra
            self.assertIsNone(affine_instances_hlsl(changed, hashlib.sha256(changed.encode()).hexdigest()))

    def test_bounded_guest_block(self):
        source = ('cbuffer vp_c3 : register(b2, space0)\n{\n'
                  '    float4 vp_c3_1_m0[4096] : packoffset(c0);\n};\n'
                  'float x = vp_c3_1_m0[0].x + vp_c3_1_m0[15u].y;\n')
        self.assertEqual(small_constant_binding(source), 2)
        second = source.replace('vp_c3', 'vp_c4').replace('b2,', 'b1,').replace('float x', 'float y')
        self.assertEqual(list(small_constant_bindings(source + second)), [2, 1])
        self.assertEqual(list(small_constant_bindings(source + second.replace('[15u]', '[i]'))), [2])
        self.assertEqual(small_constant_binding(source.replace('vp_', 'fp_').replace('b2,', 'b258,')), 258)
        for other in ('[16]', '[256]', '[index]', '[1 + 16]', ''):
            self.assertIsNone(small_constant_binding(source.replace('[15u]', other)))
        for other in (source.split('float x')[0], source.replace('c0)', 'c1)'),
                      source.replace('};', 'float4 extra; };'), source.replace('space0', 'space1'),
                      source.replace('vp_c3', 'vp_c1')):
            self.assertIsNone(small_constant_binding(other))


class IntegerFilter(unittest.TestCase):
    def test_coordinates_and_digest_guard(self):
        taps = ''.join(f'    float3 _{i} = tex.Load(int3({i}, 0, 0)).xyz;\n' for i in range(12))
        body = taps + ''.join(f'    float _{i} = a * b;\n' for i in range(12, 17))
        source = body + '    _17.w = 1.0f;\n'
        spec = [hashlib.sha256(source.encode()).hexdigest(), '18,19', '14,12', '15,13', '16']
        result = integer_filter_hlsl(source, spec)
        fast, original = result.split('    } else {\n')
        self.assertIn('_18==floor(_18) && _19==floor(_19)', fast)
        self.assertEqual(fast.count('tex.Load('), 5)
        self.assertIn('float _14 = _12;', fast)
        self.assertIn('float _15 = _13;', fast)
        self.assertIn('float _16 = 0.0f;', fast)
        self.assertTrue(original.startswith(body))
        self.assertEqual(integer_filter_hlsl(source + '\n', spec), source + '\n')
        for invalid in ('99', '16;'):
            self.assertEqual(integer_filter_hlsl(source, [*spec[:-1], invalid]), source)


class LauncherEvents(unittest.TestCase):
    def test_log_batches_yield_and_preserve_event_order(self):
        with patch.dict(sys.modules, tkinter=Mock()):
            from windows_launcher import Launcher

        app = Launcher.__new__(Launcher)
        app.root = Mock()
        app.status = Mock()
        app.inbox = queue.Queue()
        app.bridge_generation = 1
        app.process = object()
        output = []
        app.write_log = output.append
        app.navigate = lambda key: output.append(key)
        app.buttons = lambda: output.append('done')
        for _ in range(512):
            app.inbox.put(('log', 'line\n'))
        app.inbox.put(('log', 'Starting game\n'))
        app.inbox.put(('pad', 1, 'down'))
        app.inbox.put(('log', 'finished\n'))
        app.inbox.put(('done', 'play', 0))
        app.events()
        self.assertIsNotNone(app.process)
        self.assertEqual(output, ['line\n' * 512])
        app.root.after.assert_called_once_with(1, app.events)
        app.events()
        self.assertEqual(output[1:], ['Starting game\n', 'down', 'finished\n', 'done'])
        self.assertIsNone(app.process)
        self.assertEqual([call.args[0] for call in app.status.set.call_args_list],
                         ['Playing game…', 'Game closed.'])
        app.root.after.assert_called_with(25, app.events)


class ShaderMasks(unittest.TestCase):
    def test_gather_extents_only_fold_matching_base_views(self):
        source = ('Texture2D<float4> color : register(t8, space0);\n'
                  'float w = float(int2(spvTextureSize(color, uint(0), _1_dummy_parameter)).x);\n'
                  'float h = float(int2(spvTextureSize(color, uint(0), _2_dummy_parameter)).y);\n')
        result = gather_extents_hlsl(source, '8x64x32')
        self.assertIn('float w = 64.0f;', result)
        self.assertIn('float h = 32.0f;', result)
        self.assertIsNone(gather_extents_hlsl(source, '8x64x32,9x64x32'))
        for before, after in [('space0', 'space1'), ('uint(0)', 'uint(1)'), ('Texture2D', 'Texture2DArray')]:
            self.assertIsNone(gather_extents_hlsl(source.replace(before, after), '8x64x32'))
        for invalid in ('8x0x32', '8x64x32,8x64x32', '8x65536x1'):
            with self.assertRaises(ValueError):
                gather_extents_hlsl(source, invalid)

    def test_unsigned_layer_round_trip(self):
        for offset, width in [(0, 8), (16, 16), (31, 1), (16, 17), (0, 24), (30, 4), (8, 0)]:
            field = f'spvBitfieldUExtract(asuint(_1.y), {offset}u, {width}u)'
            expr = f'clamp(uint(max(round(float({field})), 0.0f)), 0u, 65535u)'
            fits = 0 < width <= 16 and offset + width <= 32
            self.assertEqual(integer_layers_hlsl(expr), field if fits else expr)
            signed = expr.replace('UExtract', 'SExtract')
            self.assertEqual(integer_layers_hlsl(signed), signed)

    def test_integer_layer_keeps_uv_guards(self):
        uv = '_3.x ? 0.0f.xxx.x : _2.x, _3.y ? 0.0f.xxx.y : _2.y'
        layer = '_3.z ? 0.0f.xxx.z : _2.z'
        src = ('float3 _2 = float3(_0.x, _0.y, float(int(_1)));\n'
               'bool3 _3 = isnan(_2);\n'
               f'float4 _4 = tex.Sample(samp, float3({uv}, {layer}));')
        self.assertEqual(integer_layers_hlsl(src), src.replace(layer, '_2.z'))
        for modified in (src.replace('float(int(_1))', '_1.z'), src.replace('_3.z', '_5.z'),
                         src.replace('bool3', '_2.z = other;\nbool3')):
            self.assertEqual(integer_layers_hlsl(modified), modified)

    def test_tile_predicates_require_opaque_mrt(self):
        source = """struct SPIRV_Cross_Output {
    float4 a : SV_Target1;
    float4 b : SV_Target3;
};
SPIRV_Cross_Output main(SPIRV_Cross_Input stage_input)
{
    SPIRV_Cross_Output stage_output;
    return stage_output;
}"""
        variant = feedback_tiles_hlsl(source)
        self.assertIn('[earlydepthstencil]', variant)
        self.assertIn('WaveActiveBitOr', variant)
        self.assertIn('firstbitlow(touched) * 8', variant)
        plain = feedback_tiles_hlsl(source, mark=False)
        self.assertEqual(plain.replace('[earlydepthstencil]\n', ''), source)
        self.assertIn('[earlydepthstencil]', plain)
        self.assertIsNone(feedback_tiles_hlsl(source.replace('SV_Target3', 'COLOR')))
        for marker in ('discard;', 'clip(x);', 'SV_Position', 'SV_Depth', 'SV_Coverage',
                       'RWTexture2D', 'InterlockedAdd', '[earlydepthstencil]'):
            self.assertIsNone(feedback_tiles_hlsl(marker + '\n' + source))
            self.assertIsNone(feedback_tiles_hlsl(marker + '\n' + source, mark=False))

    def test_position_projection_requires_matching_dataflow(self):
        lines = []

        def store(expr):
            name = f'_{len(lines) + 10}'
            lines.append(f'float {name} = {expr};')
            return name

        def row(inputs, buffer, index):
            r = f'{buffer}[{index}]'
            x = store(f'{inputs[0]} * {r}.x')
            y = store(f'mad({inputs[1]}, {r}.y, {x})')
            z = store(f'mad({inputs[2]}, {r}.z, {y})')
            return store(f'{z} + {r}.w')

        world = [row(('_1.x', '_1.y', '_1.z'), 'm', i) for i in range(3)]
        eye = [row(world, 'v', i) for i in range(3)]
        for i, axis in enumerate('xyzw'):
            lines.append(f'gl_Position.{axis} = {row(eye, "v", 5 + i)};')
        source = """cbuffer a : register(b1, space0) { float4 m[4096] : packoffset(c0); };
cbuffer b : register(b2, space0) { float4 v[4096] : packoffset(c0); };
static float4 gl_Position;
static float gl_PointSize;
static float4 _1;
struct SPIRV_Cross_Input { float4 _1 : TEXCOORD0; };
struct SPIRV_Cross_Output { precise float4 gl_Position : SV_Position; };
void vert_main() {
gl_PointSize = 1.0f;
gl_Position.x = 0.0f;
gl_Position.y = 0.0f;
gl_Position.z = 0.0f;
gl_Position.w = 1.0f;
""" + '\n'.join(lines) + """
float4 _200 = gl_Position;
_200.z = dm_gl_depth ? mad(_200.z, 0.5f, _200.w * 0.5f) : _200.z;
gl_Position = _200;
}
SPIRV_Cross_Output main(SPIRV_Cross_Input stage_input) {
_1 = stage_input._1;
vert_main();
SPIRV_Cross_Output stage_output;
stage_output.gl_Position = gl_Position;
return stage_output;
}
"""
        self.assertEqual(projected_position_hlsl(source), 5)
        for mutation in (source.replace('v[8].x', 'v[7].x'), source.replace('_1.z', '_1.x'),
                         source.replace('m[1].w', 'v[1].w'), source.replace('TEXCOORD0', 'SV_VertexID'),
                         source.replace('mad(', 'other('), source.replace('b1,', 'b3,'),
                         '#define mad wrong\n' + source, source.replace('vert_main();', 'vert_main(); side_effect();')):
            self.assertIsNone(projected_position_hlsl(mutation))

    def test_texture_dimensions_require_every_reference(self):
        source = """Texture2D<float4> a : register(t1, space0);
Texture2D<float4> b : register(t2, space0);
uint2 spvTextureSize(Texture2D<float4> Tex, uint Level, out uint Param)
{
    uint2 ret;
    Tex.GetDimensions(Level, ret.x, ret.y, Param);
    return ret;
}
uint2 x = spvTextureSize(a, 0, n) + spvTextureSize(b, 0, n);
"""
        self.assertTrue(dimensions_only_hlsl(source))
        for changed in (source + 'float4 y = b.Load(0);', source + 'read_pixels(a);',
                        source.replace('return ret;', 'return Tex.Load(0).xy;'),
                        source.replace('Texture2D<float4> b', 'Texture2DArray<float4> b'),
                        source.replace('spvTextureSize(a', 'other_spvTextureSize(a'),
                        '#define spvTextureSize load\n' + source):
            self.assertFalse(dimensions_only_hlsl(changed))

    def test_wave_depth_max_requires_unobserved_atomic(self):
        shader = """RWByteAddressBuffer fp_s0 : register(u258, space0);
float depth : SV_Depth;
void frag_main()
{
    uint _17;
    fp_s0.InterlockedMax(int(spvBitfieldInsert(0u, uint(gl_FragCoord.y), 1u, 1u)) * 4 + 0, uint(max(trunc(_1 * 16777215.0f), 0.0f)), _17);
}
"""
        grouped = wave_depth_max_hlsl(shader)
        self.assertEqual(grouped.count('WaveActiveMax('), 1)
        self.assertIn('WaveReadLaneFirst(dm_tile_addr & ~15u)', grouped)
        self.assertIn('if ((dm_tile_addr & ~15u) == dm_tile_base)', grouped)
        for word in range(4):
            self.assertIn(f'dm_tile_word == {word}u ? dm_tile_value : 0u', grouped)
        self.assertIn('if (WaveIsFirstLane())', grouped)
        self.assertIn('if (dm_tile_max[dm_tile_i] != 0u)', grouped)
        self.assertIn('InterlockedMax((dm_tile_addr & ~12u) + dm_tile_i * 4u, dm_tile_max[dm_tile_i], _17)', grouped)
        self.assertIn('InterlockedMax(dm_tile_addr, dm_tile_value, _17)', grouped)
        self.assertEqual(wave_depth_max_hlsl(grouped), grouped)
        for other in (shader.replace('SV_Depth', 'SV_Target'),
                      shader.replace('16777215.0f', '255.0f'),
                      shader.replace('uint(max', 'int(max'),
                      shader.replace('gl_FragCoord.y', '_2'),
                      shader.replace('_17);', '_17);\n    _1 = _17;'),
                      shader.replace('_17);', '_17);\n    fp_s0.Load(0);'),
                      shader + 'RWByteAddressBuffer fp_s1 : register(u2, space0);\n'):
            self.assertEqual(wave_depth_max_hlsl(other), other)

    def test_wave_counters_require_uniform_unobserved_integer_additions(self):
        shader = """cbuffer fp_c1 : register(b1, space0)
{
    float4 fp_c1_1_m0[128] : packoffset(c0);
};
RWByteAddressBuffer fp_s0 : register(u1, space0);
void frag_main()
{
    uint4 _1 = WaveActiveBallot(true);
    int _2 = asint(fp_c1_1_m0[5].x) + 4;
    uint _3 = WaveGetLaneIndex();
    if (_3 > 0u)
    {
        uint _4;
        fp_s0.InterlockedAdd(int(uint(int(uint((_2 + 12) - (asint(fp_c1_1_m0[5].x) & (-64))) >> uint(2)))) * 4 + 0, _3, _4);
    }
}
"""
        combined = wave_counters_hlsl(shader)
        self.assertIn('uint sum_4 = WaveActiveSum(_3);', combined)
        self.assertIn('if (WaveIsFirstLane()) fp_s0.InterlockedAdd(', combined)
        self.assertIn('sum_4, _4);', combined)
        self.assertEqual(wave_counters_hlsl(combined), combined)
        for other in (shader.replace('WaveActiveBallot', 'other'),
                      shader.replace('_2 + 12', '_3 + 12'),
                      shader.replace('uint _4;', '_2 += int(_3);\n        uint _4;'),
                      shader.replace('uint _3 =', 'int _3 ='),
                      shader.replace('_3, _4);', '_3, _4);\n        _3 = _4;'),
                      shader.replace('_3, _4);', '_3, _4);\n        fp_s0.Store(0, _3);'),
                      shader + 'RWTexture2D<float> image : register(u4, space0);\n'):
            self.assertEqual(wave_counters_hlsl(other), other)

    def test_native_point_size(self):
        self.assertTrue(unit_point_size('gl_PointSize = 1.0f;'))
        self.assertFalse(unit_point_size('gl_PointSize = size;'))
        self.assertFalse(unit_point_size('gl_PointSize = 1.0f; gl_PointSize = size;'))
        self.assertFalse(unit_point_size(''))

    def test_stored_face_mask_preserves_integer_bits(self):
        bits = 'float _7 = asfloat(gl_FrontFacing ? (-1) : 0);'
        typed = bits.replace('(-1) : 0', 'int(-1) : int(0)')
        uses = ' int x = asint(_7); float y = float(asint(_7));'
        self.assertEqual(integer_mask_hlsl(bits + uses),
                         typed + ' int x = asint(_7); float y = (-float(gl_FrontFacing));')
        self.assertEqual(integer_mask_hlsl(bits + ' _7 = other;' + uses), typed + ' _7 = other;' + uses)
        self.assertEqual(integer_mask_hlsl('float(asint(asfloat(_9 ? (-1) : 0)))'), '(-float(_9))')

    def test_front_face_sign_round_trip(self):
        mask = 'float(asint(asfloat(gl_FrontFacing ? (-1) : 0)))'
        sign = f'float(asint(mad({mask}, -2.0f, -1.0f)) > 0)'
        self.assertEqual(integer_mask_hlsl(sign), 'float(gl_FrontFacing)')
        # Some variants use the same sign test inside a second mask.
        nested = f'float(uint(-((asint(mad({mask}, -2.0f, -1.0f)) > 0) ? (-1) : 0)))'
        self.assertEqual(integer_mask_hlsl(nested),
                         'float(uint(-((gl_FrontFacing) ? int(-1) : int(0))))')
        self.assertEqual(integer_mask_hlsl(f'float x = {mask};'), 'float x = (-float(gl_FrontFacing));')
        self.assertEqual(integer_mask_hlsl(sign.replace('> 0', '< 0')),
                         'float(asint(mad((-float(gl_FrontFacing)), -2.0f, -1.0f)) < 0)')
        self.assertEqual(integer_mask_hlsl('flag ? (-1) : 0)'), 'flag ? int(-1) : int(0))')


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
            'windows_fsr3\tv1\thandheld\n'
            'windows_save_calendar\tcurrent\tinfo.sav\t128\t0\t4\t8\t12\t16\t20\n'
            'windows_fsr3\tv0\tdocked\n'
            'windows_fsr3_scene\tv0\tdocked\tav\tap\tbv\tbp\t0.8\t0.70588235\t0.6\n'
            'windows_fsr3_direct\tv0\tdocked\tcv\tcp\n'
            'fps_plan\tcurrent\tclock\t-\t1\n'
            'fps_memory\tcurrent\ttime_step_pair_f32\t%0x0\t1\t60:0.066666667\n',
            encoding='utf-8')
        self.profile = library.game.Game(self.work)

    def launch(self, version, enabled, cache=None, dxil_override=None, mode='handheld', display=None, **overrides):
        settings = dict(version=version, shaders='shaders', source='sample', mode=mode)
        build = dict(key=library.build_key(settings), directory='test',
                     id='0100000000000000', modules=['main'], dlc_count=0)
        (self.work / 'windows-build.json').write_text(json.dumps(build), encoding='utf-8')
        settings['realtime'] = enabled
        if display is not None:
            settings.update(display)
        if dxil_override is not None:
            settings['dxil_override'] = str(dxil_override)
        if cache is not None:
            settings['pipeline_cache'] = str(cache)
        with patch.object(library.game, 'load', return_value=self.profile), \
                patch.dict(os.environ, overrides, clear=True):
            _, env = library.launch_spec(settings, self.work, self.host)
            self.assertNotIn('DM_HORIZON_FPS_PLAN', os.environ)
            return env

    def test_save_calendar_requires_matching_module(self):
        key = 'DM_WINDOWS_SAVE_CALENDAR'
        self.assertNotIn(key, self.launch(1, True, DM_WINDOWS_SAVE_CALENDAR='inherited'))
        metadata = self.work / 'windows-builds/test/nso/main.fixups.tsv'
        metadata.parent.mkdir(parents=True, exist_ok=True)
        metadata.write_text('# BUILD_ID\told\n', encoding='utf-8')
        self.assertNotIn(key, self.launch(1, True))
        metadata.write_text('# BUILD_ID\tcurrent\n', encoding='utf-8')
        self.assertNotIn(key, self.launch(0, False))
        self.assertEqual(self.launch(1, True)[key], 'info.sav 128 0 4 8 12 16 20')

    def test_pipeline_recovery_modes(self):
        for mode in ('full', 'background', 'history', 'off'):
            env = self.launch(1, True, display={'pipeline_mode': mode})
            self.assertEqual(env['DM_D3D12_STARTUP_PIPELINES'], mode)
            self.assertEqual('DM_D3D12_SEED_VERSION' in env, mode in ('full', 'background'))
            self.assertEqual(env['DM_D3D12_PIPELINE_LOOKAHEAD'], '0' if mode == 'off' else '1')
            if mode == 'off':
                for key in ('SCAN_PIPELINES', 'PREFETCH_COMPUTE', 'PREDICT_GRAPHICS'):
                    self.assertEqual(env['DM_D3D12_' + key], '0')
        original = self.launch(1, False)['DM_D3D12_SEED_VERSION']
        (self.work / 'pso_manifest.tsv').touch()
        self.assertNotEqual(original, self.launch(1, False)['DM_D3D12_SEED_VERSION'])

    def test_sgsr_uses_spatial_scene_without_a_dsp(self):
        with patch.object(library, 'hexagon_available', return_value=False):
            env = self.launch(0, False, mode='docked', display={'upscaler': 'sgsr'})
        self.assertEqual(env['DM_WINDOWS_UPSCALER'], 'sgsr')
        self.assertEqual(env['DM_D3D12_FSR1_SCENE'], 'av/ap,bv/bp,cv/cp')
        self.assertNotIn('DM_D3D12_FSR3_SCENE', env)

    def test_hexagon_needs_a_module_and_uses_spatial_scene_selection(self):
        with patch.object(library, 'hexagon_available', return_value=False):
            with self.assertRaisesRegex(ValueError, 'Hexagon'):
                self.launch(0, False, mode='docked', display={'upscaler': 'hexagon'})
        with patch.object(library, 'hexagon_available', return_value=True):
            env = self.launch(0, False, mode='docked', display={'upscaler': 'hexagon'})
        self.assertEqual(env['DM_WINDOWS_UPSCALER'], 'hexagon')
        self.assertEqual(env['ADSP_LIBRARY_PATH'], str(self.host.resolve().parent))
        self.assertEqual(env['DM_D3D12_FSR1_SCENE'], 'av/ap,bv/bp,cv/cp')
        self.assertNotIn('DM_D3D12_FSR3_SCENE', env)

    def test_fps_observes_native_scene_without_enabling_an_upscaler(self):
        env = self.launch(0, False, mode='docked', display={'show_fps': True})
        self.assertEqual(env['DM_D3D12_FPS_SCENE'], 'av/ap,bv/bp,cv/cp')
        self.assertEqual(env['DM_WINDOWS_UPSCALER'], 'off')
        self.assertNotIn('DM_D3D12_FSR1_SCENE', env)
        self.assertNotIn('DM_D3D12_FSR3_SCENE', env)
        self.assertNotIn('DM_D3D12_FPS_SCENE', self.launch(0, False, mode='docked', DM_D3D12_FPS_SCENE='old'))
        self.assertNotIn('DM_D3D12_FPS_SCENE', self.launch(1, False, display={'show_fps': True}))

    def test_display_preferences_are_launch_only(self):
        for mode, show_fps, borderless in [('windowed', False, '0'), ('borderless', True, '1'),
                                           ('windowed', True, '0'), ('borderless', False, '1')]:
            env = self.launch(1, False, display={'display_mode': mode, 'show_fps': show_fps})
            self.assertEqual(env['DM_WINDOWS_BORDERLESS'], borderless)
            self.assertEqual(env['DM_WINDOWS_SHOW_FPS'], str(int(show_fps)))
        env = self.launch(1, False, DM_WINDOWS_BORDERLESS='1', DM_WINDOWS_SHOW_FPS='1')
        self.assertEqual((env['DM_WINDOWS_BORDERLESS'], env['DM_WINDOWS_SHOW_FPS']), ('0', '0'))

    def test_upscale_preferences_reuse_the_prepared_build(self):
        for quality, sharpening in [('quality', '1'), ('performance', '0')]:
            env = self.launch(1, False, display={'upscaler': 'fsr1', 'upscale_quality': quality})
            self.assertEqual(env['DM_WINDOWS_UPSCALER'], 'fsr1')
            self.assertEqual(env['DM_WINDOWS_UPSCALE_QUALITY'], 'quality')
            self.assertEqual(env['DM_WINDOWS_UPSCALE_SHARPENING'], sharpening)
        env = self.launch(1, False, display={'upscaler': 'fsr1', 'upscale_quality': 'performance',
                                             'upscale_sharpening': True})
        self.assertEqual(env['DM_WINDOWS_UPSCALE_SHARPENING'], '1')
        env = self.launch(1, False)
        self.assertEqual(env['DM_WINDOWS_UPSCALER'], 'off')

    def test_scene_presets_override_native_scale_only_for_profiled_rendering(self):
        with patch.object(library, 'probe_fsr3', return_value=True):
            for quality, scale in [('quality', '0.8'), ('balanced', '0.70588235'), ('performance', '0.6')]:
                env = self.launch(0, False, mode='docked', DM_RENDER_SCALE='native',
                                  display={'upscaler': 'fsr3', 'upscale_quality': quality})
                self.assertEqual(env['DM_D3D12_FSR3_SCENE'], 'av/ap,bv/bp,cv/cp')
                self.assertEqual(env['DM_RENDER_SCALE'], scale)
            env = self.launch(1, False, DM_D3D12_FSR3_SCENE='stale', display={'upscaler': 'fsr3'})
            self.assertNotIn('DM_D3D12_FSR3_SCENE', env)

    def test_sgsr2_requires_scene_and_new_host(self):
        display = {'upscaler': 'sgsr2', 'upscale_quality': 'balanced'}
        with patch.object(library, 'temporal_capabilities', return_value=(True, True, True)):
            env = self.launch(0, False, mode='docked', display=display)
            self.assertEqual(env['DM_WINDOWS_UPSCALER'], 'sgsr2')
            self.assertEqual(env['DM_D3D12_FSR3_SCENE'], 'av/ap,bv/bp,cv/cp')
            self.assertEqual(env['DM_RENDER_SCALE'], '0.70588235')
            self.assertNotIn('DM_D3D12_FSR1_SCENE', env)
            env = self.launch(1, False, mode='handheld', display=display)
            self.assertEqual(env['DM_WINDOWS_UPSCALER'], 'fsr1')
        with patch.object(library, 'temporal_capabilities', return_value=(True, True, False)):
            env = self.launch(0, False, mode='docked', display=display)
            self.assertEqual(env['DM_WINDOWS_UPSCALER'], 'fsr1')
            self.assertNotIn('DM_D3D12_FSR3_SCENE', env)

    def test_scene_preset_requires_scene_camera_support(self):
        with patch.object(library.game, 'load', return_value=self.profile):
            self.assertEqual(library.fsr3_display_modes('sample', scene=False), {('v1', 'handheld')})
        with patch.object(library, 'fsr3_capabilities', return_value=(True, False)):
            env = self.launch(0, False, mode='docked', DM_RENDER_SCALE='native', display={'upscaler': 'fsr3'})
            self.assertEqual(env['DM_WINDOWS_UPSCALER'], 'fsr1')
            self.assertEqual(env['DM_RENDER_SCALE'], 'native')
            self.assertNotIn('DM_D3D12_FSR3_SCENE', env)

    def test_fsr3_requires_the_verified_version_mode_and_device(self):
        display = {'upscaler': 'fsr3', 'upscale_quality': 'balanced', 'upscale_sharpening': False}
        with patch.object(library, 'probe_fsr3', return_value=True) as probe:
            for version, mode in [(0, 'handheld'), (1, 'docked')]:
                env = self.launch(version, False, mode=mode, display=display)
                self.assertEqual((env['DM_WINDOWS_UPSCALER'], env['DM_WINDOWS_UPSCALE_QUALITY']), ('fsr1', 'quality'))
            probe.assert_not_called()
            env = self.launch(1, False, display=display)
            self.assertEqual((env['DM_WINDOWS_UPSCALER'], env['DM_WINDOWS_UPSCALE_QUALITY']), ('fsr3', 'balanced'))
            self.assertEqual(env['DM_WINDOWS_UPSCALE_SHARPENING'], '0')
            probe.assert_called_once_with(self.host)
        with patch.object(library, 'probe_fsr3', return_value=False):
            env = self.launch(1, False, display=display)
        self.assertEqual((env['DM_WINDOWS_UPSCALER'], env['DM_WINDOWS_UPSCALE_QUALITY']), ('fsr1', 'quality'))

    def test_elapsed_frame_step(self):
        self.assertNotIn('DM_FPS_ELAPSED_STEP', self.launch(1, False))
        self.profile = library.game.load('0100F2C0115B6000')
        env = self.launch(720896, False)
        self.assertEqual(env['DM_FPS_TARGET'], '60')
        self.assertEqual(env['DM_FPS_ELAPSED_STEP'], '1')
        self.assertNotIn('DM_HORIZON_FPS_PLAN', env)
        self.assertEqual(self.launch(720896, False, DM_FPS_TARGET='0')['DM_FPS_TARGET'], '0')

    def test_resolution_controls_are_scoped_and_override_temporal_presets(self):
        title = '0100F2C0115B6000'
        self.profile = library.game.load(title)
        folder = self.work / 'windows-builds' / 'test' / 'nso'
        folder.mkdir(parents=True)
        build = self.profile.builds()['v720896']['main']
        (folder / 'main.fixups.tsv').write_text(f'# FIXED_VIEW\t1\n# NATIVE_VIEW\t1\n# BUILD_ID\t{build}\n')
        settings = dict(dynamic_resolution=False, resolution='720p')
        def launch(**extra):
            return self.launch(720896, False, mode='docked', display=dict(settings, **extra))
        self.assertEqual(launch()['DM_RENDER_SCALE'], 'fixed:0.66666667')
        spatial = launch(upscaler='fsr1')
        self.assertIn('DM_D3D12_FSR1_SCENE', spatial)
        self.assertNotIn('DM_D3D12_FSR3_SCENE', spatial)
        self.assertNotIn('DM_D3D12_FEEDBACK_TRIANGLE', spatial)
        self.assertEqual(spatial['DM_D3D12_OVERLAP_PRESENT'], '1')
        self.assertEqual(spatial['DM_D3D12_PREFIX_PROGRESS'], '1')
        self.assertEqual(launch(resolution='1080p')['DM_RENDER_SCALE'], 'native')
        self.assertNotIn('DM_D3D12_FSR1_SCENE', launch(resolution='1080p', upscaler='fsr1'))
        self.assertEqual(launch(dynamic_resolution=True)['DM_RENDER_SCALE'], '1')
        self.assertNotIn('DM_RENDER_SCALE', self.launch(720896, False, display=settings))
        self.assertNotIn('DM_RENDER_SCALE', self.launch(0, False, mode='docked', display=settings))
        with patch.object(library, 'probe_fsr3', return_value=True):
            self.assertEqual(launch(upscaler='fsr3', upscale_quality='performance')['DM_RENDER_SCALE'],
                             'fixed:0.66666667')
            self.assertEqual(launch(upscaler='fsr3', resolution='1080p')['DM_WINDOWS_UPSCALER'], 'off')
        self.profile = library.game.load('01007EF00011E000')
        self.assertEqual(self.launch(1114112, False, mode='docked', display=settings)['DM_RENDER_SCALE'], '0.8')

    def test_native_scene_requires_docked_mode_and_rewritten_view_stub(self):
        title = '0100F2C0115B6000'
        self.profile = library.game.load(title)
        self.assertEqual(library.profile_info(title, [720896], 0)['mode'], 'docked')
        self.assertNotIn('DM_RENDER_SCALE', self.launch(720896, False, mode='docked'))
        folder = self.work / 'windows-builds' / 'test' / 'nso'
        folder.mkdir(parents=True)
        (folder / 'main.fixups.tsv').write_text('# NATIVE_VIEW\t1\n', encoding='utf-8')
        env = self.launch(720896, False, mode='docked')
        self.assertEqual(env['DM_RENDER_SCALE'], 'native')
        self.assertEqual(env['DM_D3D12_EARLY_SUBMIT'], 'adaptive6')
        plan = 'DM_D3D12_SUBMIT_DRAWS'
        progress = 'DM_D3D12_PREFIX_PROGRESS'
        self.assertEqual(env[progress], '1')
        self.assertNotIn(progress, self.launch(720896, False))
        self.assertNotIn(progress, self.launch(720896, False, mode='docked', **{plan: '0'}))
        self.assertEqual(self.launch(720896, False, mode='docked', **{progress: '0'})[progress], '0')
        self.assertEqual(env[plan], '900 128 272 416 464 560 896')
        self.assertNotIn(plan, self.launch(720896, False))
        self.assertNotIn(plan, self.launch(0, False, mode='docked'))
        self.assertNotIn(plan, self.launch(720896, False, mode='docked', DM_D3D12_EARLY_SUBMIT='adaptive'))
        self.assertEqual(self.launch(720896, False, mode='docked', **{plan: '0'})[plan], '0')
        overlap = 'DM_D3D12_OVERLAP_PRESENT'
        self.assertEqual(self.launch(720896, False, mode='docked')[overlap], '1')
        self.assertEqual(self.launch(720896, False, mode='docked', **{overlap: '0'})[overlap], '0')
        self.assertNotIn(overlap, self.launch(720896, False))
        self.assertNotIn(overlap, self.launch(0, False, mode='docked'))
        for key in ('DM_HORIZON_MAIN_SPARE', 'DM_HORIZON_WORKER_SPARE', 'DM_HORIZON_WORKER_POOL',
                    'DM_D3D12_SPLIT_STORAGE_COPY', 'DM_D3D12_MAPPED_STORAGE', 'DM_D3D12_MATCH_FEEDBACK_LAYOUT',
                    'DM_D3D12_OVERLAP_REGISTRATION', 'DM_D3D12_PREDICATE_FEEDBACK',
                    'DM_D3D12_PROJECT_POSITIONS', 'DM_D3D12_CACHE_GUEST_PAGES'):
            self.assertEqual(env[key], '1')
            self.assertEqual(self.launch(720896, False, **{key: '0'})[key], '0')
            self.assertNotIn(key, self.launch(0, False))
        self.assertEqual(env['DM_HORIZON_WRITE_WATCH'], '1')
        self.assertEqual(env['DM_D3D12_WATCH_INPUTS'], '1')
        self.assertNotIn('DM_D3D12_COMPACT_POSITIONS', env)
        self.assertEqual(self.launch(720896, False, DM_D3D12_COMPACT_POSITIONS='1')['DM_D3D12_COMPACT_POSITIONS'], '1')
        self.assertEqual(self.launch(720896, False, DM_D3D12_WATCH_INPUTS='0')['DM_D3D12_WATCH_INPUTS'], '0')
        self.assertNotIn('DM_D3D12_WATCH_INPUTS', self.launch(0, False))
        self.assertEqual(env['DM_D3D12_GPU_PREDICATION'], '1')
        self.assertNotIn('DM_RENDER_SCALE', self.launch(720896, False))
        self.assertNotIn('DM_D3D12_GROUP_FEEDBACK', self.launch(0, False, mode='docked'))
        env = self.launch(720896, False, mode='docked', DM_RENDER_SCALE='1', DM_D3D12_GPU_PREDICATION='0')
        self.assertEqual(env['DM_RENDER_SCALE'], '1')
        self.assertEqual(env['DM_D3D12_GPU_PREDICATION'], '0')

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
        self.assertEqual(env['DM_D3D12_STARTUP_PIPELINES'], 'full')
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
        self.assertEqual(self.launch(1, False, cache)[key], str(cache))
        self.assertEqual(self.launch(1, False)['DM_D3D12_PROFILE_DIR'], str(self.work.resolve()))
        self.assertNotIn(key, self.launch(1, False, DM_D3D12_PIPELINE_CACHE='0'))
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

    def test_dense_sampled_texture_placement(self):
        with (self.work / 'game.tsv').open('a', encoding='utf-8') as file:
            file.write('windows_d3d12_preset\tv1\tpipelined\n')
            file.write('windows_d3d12_preset\tv1\tdense\n')
        self.profile = library.game.Game(self.work)
        key = 'DM_D3D12_PLACE_SAMPLED'
        self.assertEqual(self.launch(1, False)[key], '1')
        self.assertEqual(self.launch(1, False, DM_D3D12_PLACE_SAMPLED='0')[key], '0')
        self.assertNotIn(key, self.launch(0, False))
        retained = 'DM_D3D12_RETAIN_SAMPLED_VIEWS'
        self.assertEqual(self.launch(1, False)[retained], '1')
        self.assertEqual(self.launch(1, False, DM_D3D12_RETAIN_SAMPLED_VIEWS='0')[retained], '0')
        self.assertNotIn(retained, self.launch(0, False))

    def test_feedback_triangle_requires_verified_pair_and_native_geometry(self):
        with (self.work / 'game.tsv').open('a', encoding='utf-8') as file:
            for build in ('v1', 'v2'):
                file.write(f'windows_d3d12_preset\t{build}\tpipelined\nwindows_d3d12_preset\t{build}\tdense\n')
            file.write('windows_feedback_triangle\tv1\t0123456789abcdef\tfedcba9876543210\n')
            file.write('windows_feedback_triangle_xyz\tv1\tfedcba9876543210\t0123456789abcdef\n')
        self.profile = library.game.Game(self.work)
        key = 'DM_D3D12_FEEDBACK_TRIANGLE'
        xyz = key + '_XYZ'
        self.assertEqual(self.launch(1, False, DM_RENDER_SCALE='native')[xyz], 'fedcba9876543210 0123456789abcdef')
        self.assertNotIn(xyz, self.launch(1, False))
        self.assertNotIn(xyz, self.launch(2, False, DM_RENDER_SCALE='native'))
        self.assertNotIn(xyz, self.launch(1, False, DM_RENDER_SCALE='native', **{key: '0'}))
        self.assertEqual(self.launch(1, False, DM_RENDER_SCALE='native', **{xyz: '0'})[xyz], '0')
        self.assertNotIn(key, self.launch(1, False))
        self.assertNotIn(key, self.launch(2, False, DM_RENDER_SCALE='native'))
        self.assertNotIn(key, self.launch(1, False, DM_RENDER_SCALE='native', DM_D3D12_PROJECT_POSITIONS='0'))
        self.assertEqual(self.launch(1, False, DM_RENDER_SCALE='native')[key], '0123456789abcdef fedcba9876543210')
        self.assertEqual(self.launch(1, False, DM_RENDER_SCALE='native', DM_D3D12_FEEDBACK_TRIANGLE='0')[key], '0')

    def test_feedback_visibility_requires_verified_native_pair(self):
        with (self.work / 'game.tsv').open('a', encoding='utf-8') as file:
            for build in ('v1', 'v2'):
                file.write(f'windows_d3d12_preset\t{build}\tpipelined\nwindows_d3d12_preset\t{build}\tdense\n')
            file.write('windows_feedback_visibility\tv1\t0123456789abcdef\tfedcba9876543210\n')
        self.profile = library.game.Game(self.work)
        key = 'DM_D3D12_FEEDBACK_VISIBILITY'
        self.assertNotIn(key, self.launch(1, False))
        self.assertNotIn(key, self.launch(2, False, DM_RENDER_SCALE='native'))
        self.assertNotIn(key, self.launch(1, False, DM_RENDER_SCALE='native', DM_D3D12_PREDICATE_FEEDBACK='0'))
        self.assertEqual(self.launch(1, False, DM_RENDER_SCALE='native')[key], '0123456789abcdef fedcba9876543210')
        self.assertEqual(self.launch(1, False, DM_RENDER_SCALE='native', DM_D3D12_FEEDBACK_VISIBILITY='0')[key], '0')

    def test_feedback_tiles_require_profile_and_native_dimensions(self):
        with (self.work / 'game.tsv').open('a', encoding='utf-8') as file:
            file.write('windows_d3d12_preset\tv1\tpipelined\nwindows_d3d12_preset\tv1\tdense\n')
            file.write('windows_feedback_tiles\tv1\t0123456789abcdef\n')
        self.profile = library.game.Game(self.work)
        key = 'DM_D3D12_FEEDBACK_TILES'
        self.assertNotIn(key, self.launch(1, False))
        self.assertEqual(self.launch(1, False, DM_RENDER_SCALE='native')[key], '1')
        self.assertNotIn(key, self.launch(1, False, DM_RENDER_SCALE='native', DM_D3D12_PREDICATE_FEEDBACK='0'))
        self.assertEqual(self.launch(1, False, DM_RENDER_SCALE='native', DM_D3D12_FEEDBACK_TILES='0')[key], '0')

    def test_pipelined_graphics_preset_uses_the_guest_clock(self):
        with (self.work / 'game.tsv').open('a', encoding='utf-8') as file:
            file.write('windows_d3d12_preset\tv1\tpipelined\n')
            file.write('windows_d3d12_preset\tv1\tasync_game\n')
        self.profile = library.game.Game(self.work)

        env = self.launch(1, False, DM_D3D12_EARLY_SUBMIT='0')
        self.assertEqual(env['DM_D3D12_EARLY_SUBMIT'], '0')
        self.assertNotIn('DM_D3D12_PLACE_SAMPLED', env)
        self.assertEqual(env['DM_D3D12_STARTUP_PIPELINES'], 'full')
        self.assertEqual(env['DM_D3D12_ASYNC_GAME'], '1')
        self.assertEqual(self.launch(1, False, DM_D3D12_ASYNC_GAME='0')['DM_D3D12_ASYNC_GAME'], '0')
        self.assertNotIn('DM_D3D12_ASYNC_GAME', self.launch(0, False))
        self.assertEqual(env['DM_D3D12_RETIRE_UPLOADS'], '2')
        self.assertEqual(self.launch(1, False, DM_D3D12_RETIRE_UPLOADS='1')['DM_D3D12_RETIRE_UPLOADS'], '1')
        self.assertEqual(env['DM_D3D12_POOL_SAMPLED_SLICES'], '1')
        self.assertEqual(self.launch(1, False, DM_D3D12_POOL_SAMPLED_SLICES='0')['DM_D3D12_POOL_SAMPLED_SLICES'], '0')
        self.assertIn('DM_D3D12_PIPELINE_CACHE_FILE', env)
        self.assertNotIn('DM_HORIZON_FPS_PLAN', env)
        self.assertEqual(self.launch(0, False)['DM_D3D12_STARTUP_PIPELINES'], 'full')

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
