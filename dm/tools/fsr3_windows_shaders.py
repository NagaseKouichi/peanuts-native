#!/usr/bin/env python3
"""Build the pinned AMD FSR 3.1 passes as DXIL from the in-tree SPIR-V."""

import argparse
from pathlib import Path
import re
import struct
import subprocess
import tempfile


# Use the same shader permutations as the Android host on drivers where it
# uses wave-free single-pass downsampling. Bindings remain in descriptor set 0.
PASSES = (
    'prepare_inputs', 'luma_pyramid_nowave', 'shading_change_pyramid_nowave',
    'shading_change', 'prepare_reactivity', 'luma_instability',
    'accumulate', 'accumulate_sharpen', 'rcas',
)
SOURCE = Path(__file__).resolve().parents[1] / 'gfx/vk_android/fsr3'
SPD_PASSES = ('luma_pyramid_nowave', 'shading_change_pyramid_nowave')


def spirv_bytes(header):
    array = header.read_text(encoding='utf-8').partition('{')[2].partition('}')[0]
    words = [int(word, 16) for word in re.findall(r'0x[0-9A-Fa-f]+', array)]
    if not words or words[0] != 0x07230203:
        raise ValueError(f'Invalid FSR 3.1 SPIR-V module in {header.name}')
    return struct.pack(f'<{len(words)}I', *words)


def widen_spd_storage(hlsl):
    # R16G16B16A16_FLOAT permits typed UAV reads on more D3D12 devices.
    # The pyramid uses only XY, with the same 16-bit precision.
    source = hlsl.read_text(encoding='utf-8')
    source, declarations = re.subn(r'RWTexture2D<float2>(\s+rw_spd_mip[0-5]\s*:)', r'RWTexture2D<float4>\1', source)
    source, stores = re.subn(r'(rw_spd_mip[0-5]\[[^\n]*?\]\s*=\s*)([^\n;]+)\.xy;', r'\1\2;', source)
    if declarations != 6 or stores < 6:
        raise ValueError(f'Unexpected SPD texture declarations or stores in {hlsl.name}')
    hlsl.write_text(source, encoding='utf-8')


def use_lanczos_table(hlsl):
    # Each row of the bicubic history filter uses the same four normalized
    # weights. Interpolate the table at texel centres instead of evaluating
    # four pairs of sines and normalizing again for each row and column.
    source = hlsl.read_text(encoding='utf-8')
    pattern = r'(float4 Lanczos2\(float4 fColor0, float4 fColor1, float4 fColor2, float4 fColor3, float t\)\s*\{).*?\n\}'
    replacement = r'''\1
    float4 w = r_lanczos_lut.SampleLevel(s_LinearClamp, float2((t * 255 + 0.5) / 256, 0.5), 0);
    return fColor0 * w.x + fColor1 * w.y + fColor2 * w.z + fColor3 * w.w;
}'''
    source, count = re.subn(pattern, replacement, source, flags=re.S)
    if count != 1 or source.count('r_lanczos_lut') != 2:
        raise ValueError(f'Unexpected Lanczos filter in {hlsl.name}')
    hlsl.write_text(source, encoding='utf-8')


def build(output, cross, dxc):
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='.fsr3-dxil-', dir=output) as temporary:
        work = Path(temporary)
        camera = SOURCE.parents[1] / 'd3d12/fsr3_camera.hlsl'
        subprocess.run([dxc, '-T', 'cs_6_2', '-E', 'main', '-WX', '-Fh', str(work / 'fsr3_camera_dxil.h'),
                        '-Vn', 'fsr3_camera_dxil', str(camera)], check=True)
        for filename in PASSES:
            name = 'fsr3_' + filename
            source, hlsl, header = (work / (name + ext) for ext in ('.spv', '.hlsl', '_dxil.h'))
            source.write_bytes(spirv_bytes(SOURCE / f'{name}.h'))
            subprocess.run([cross, str(source), '--hlsl', '--shader-model', '62', '--output', str(hlsl)],
                           check=True)
            if filename in SPD_PASSES:
                widen_spd_storage(hlsl)
            if filename in ('accumulate', 'accumulate_sharpen'):
                use_lanczos_table(hlsl)
            # SPIRV-Cross emits literal bit shifts in its bitfield helpers.
            options = ['-WX', '-Wno-ambig-lit-shift']
            # DXC optimization of this translated pass crashes ARM64 WARP
            # during dispatch. The other passes retain normal optimization.
            if filename == 'shading_change_pyramid_nowave':
                subprocess.run([dxc, '-T', 'cs_6_2', '-E', 'main', *options, '-Od',
                                '-Fh', str(work / 'fsr3_spd_software_dxil.h'),
                                '-Vn', 'fsr3_spd_software_dxil', str(hlsl)], check=True)
            subprocess.run([dxc, '-T', 'cs_6_2', '-E', 'main', *options, '-Fh', str(header),
                            '-Vn', name + '_dxil', str(hlsl)], check=True)
        for header in work.glob('*_dxil.h'):
            header.replace(output / header.name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    parser.add_argument('--spirv-cross', default='spirv-cross')
    parser.add_argument('--dxc', default='dxc')
    args = parser.parse_args()
    try:
        build(args.output, args.spirv_cross, args.dxc)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f'[RED] FSR 3.1 shader build: {error}\n')


if __name__ == '__main__':
    main()
