"""Verify SPIR-V to DXIL translation and D3D12 shader execution on Windows ARM64."""

import argparse
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

REPO = Path(__file__).resolve().parents[3]


def check_early_depth(dxc, work):
    sys.path.insert(0, str(REPO / 'scripts'))
    from translate_windows_shaders import compile_program

    source = work / 'storage.hlsl'
    target = work / 'storage.dxil'
    control = work / 'control.dxil'
    for label, extra, effect, eligible in (
            ('read', '', '', True),
            ('dead discard', '', 'if (false) discard;', True),
            ('discard', '', 'if (!value) discard;', False),
            ('write', '', 'data.Store(4, value);', False),
            ('atomic', '', 'data.InterlockedAdd(4, value);', False),
            ('depth', 'float depth : SV_Depth;', 'result.depth = 0.5;', False),
            ('coverage', 'uint mask : SV_Coverage;', 'result.mask = value;', False)):
        code = f"""RWByteAddressBuffer data : register(u0);
struct SPIRV_Cross_Output {{ float4 color : SV_Target0; {extra} }};
SPIRV_Cross_Output main()
{{
    SPIRV_Cross_Output result;
    uint value = data.Load(0);
    result.color = asfloat(value).xxxx;
    {effect}
    return result;
}}
"""
        source.write_text(code, encoding='utf-8')
        compile_program(dxc, 'ps', '6_0', target, source)
        if eligible:
            code = code.replace('SPIRV_Cross_Output main', '[earlydepthstencil]\nSPIRV_Cross_Output main')
        source.write_text(code, encoding='utf-8')
        subprocess.run([dxc, '-E', 'main', '-T', 'ps_6_0', '-Fo', control, source], check=True)
        if target.read_bytes() != control.read_bytes():
            raise RuntimeError(f'Unexpected early depth selection for {label}')
    print('Read-only pixel storage and late depth exclusions passed')


def run():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--spirv-cross', required=True, type=Path)
    parser.add_argument('--dxc', required=True, type=Path)
    parser.add_argument('--host', required=True, type=Path)
    parser.add_argument('--fixtures-out', type=Path, help='export the verified synthetic DXIL library')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='nxnative-windows-shaders-') as temp:
        work = Path(temp)
        check_early_depth(args.dxc, work)
        spirv, dxil = work / 'spv', work / 'dxil'
        spirv.mkdir()
        for stage, entry in (('vs', 'vertex_main'), ('ps', 'fragment_main')):
            subprocess.run([args.dxc, '-spirv', '-D', 'SPIRV_TEST', '-fspv-target-env=vulkan1.3',
                            '-E', entry, '-T', f'{stage}_6_0', '-Fo', spirv / f'{stage}.spv',
                            REPO / 'windows/host/sprite_preview.hlsl'], check=True)
        translate = [sys.executable, REPO / 'scripts/translate_windows_shaders.py', spirv,
                     dxil, '--spirv-cross', args.spirv_cross, '--dxc', args.dxc]
        subprocess.run(translate, check=True)
        if (dxil / 'vs.lower-left.dxil').read_bytes() == (dxil / 'vs.dxil').read_bytes():
            raise RuntimeError('Lower-left vertex shader must reverse clip-space Y')
        subprocess.run([args.host, '--test-dxil', dxil / 'vs.dxil', dxil / 'ps.dxil'], check=True)

        # The vertex shader exports an extra varying before one the pixel shader reads.
        # SPIR-V links by location, while independently packed D3D registers differ.
        signature_spirv, signature_dxil = work / 'pair-spv', work / 'pair-dxil'
        signature_spirv.mkdir()
        vs, ps = '0000000000000001', '0000000000000002'
        source = (REPO / 'windows/host/sprite_preview.hlsl').read_text(encoding='utf-8')
        source = source.replace('    float2 uv : TEXCOORD0;', '#ifdef VERTEX_LINK_TEST\n'
                                '    [[vk::location(0)]] float4 earlier : TEXCOORD0;\n#endif\n'
                                '    [[vk::location(1)]] float2 uv : TEXCOORD1;\n'
                                '#ifdef VERTEX_LINK_TEST\n'
                                '    [[vk::location(2)]] float4 flatTint : TEXCOORD2;\n#else\n'
                                '    [[vk::location(2)]] nointerpolation float4 flatTint : TEXCOORD2;\n#endif')
        source = source.replace('    output.uv = uv;', '#ifdef VERTEX_LINK_TEST\n'
                                '    output.earlier = 1;\n#endif\n    output.uv = uv;\n    output.flatTint = 1;')
        source = source.replace('float4(color.rg, 0, 0.5)', 'float4(color.rg * input.flatTint.x, 0, 0.5)')
        fixture = work / 'pair.hlsl'
        fixture.write_text(source, encoding='utf-8')
        for stage, entry, key in (('vs', 'vertex_main', vs), ('ps', 'fragment_main', ps)):
            defines = ['-D', 'VERTEX_LINK_TEST'] if stage == 'vs' else []
            subprocess.run([args.dxc, '-spirv', '-D', 'SPIRV_TEST', *defines, '-fspv-target-env=vulkan1.3',
                            '-E', entry, '-T', f'{stage}_6_0', '-Fo', signature_spirv / f'{key}.spv', fixture],
                           check=True)
        pairs = work / 'shader_pairs.tsv'
        pairs.write_text(f'{vs}\t{ps}\n', encoding='utf-8')
        subprocess.run([*translate[:2], signature_spirv, signature_dxil, *translate[4:], '--shader-pairs', pairs],
                       check=True)
        subprocess.run([args.host, '--test-dxil', signature_dxil / f'{vs}.linked-{ps}.dxil',
                        signature_dxil / f'{ps}.linked-{vs}.dxil'], check=True)

        (spirv / 'bad.spv').write_bytes(b'not spir-v')
        rejected = work / 'rejected'
        translate[3] = rejected
        failure = subprocess.run(translate, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                 encoding='utf-8', check=False)
        if not failure.returncode or rejected.exists() or 'bad.spv' not in failure.stdout:
            raise RuntimeError(f'Invalid shader batch was not rejected: {failure.stdout}')
        print('Invalid SPIR-V rejected without publishing a partial DXIL library')
        if args.fixtures_out:
            shutil.copytree(dxil, args.fixtures_out)


if __name__ == '__main__':
    run()
