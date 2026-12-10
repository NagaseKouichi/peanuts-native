"""Verify SPIR-V to DXIL translation and D3D12 shader execution on Windows ARM64."""

import argparse
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

REPO = Path(__file__).resolve().parents[3]


def run():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--spirv-cross', required=True, type=Path)
    parser.add_argument('--dxc', required=True, type=Path)
    parser.add_argument('--host', required=True, type=Path)
    parser.add_argument('--fixtures-out', type=Path, help='export the verified synthetic DXIL library')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='nxnative-windows-shaders-') as temp:
        work = Path(temp)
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
