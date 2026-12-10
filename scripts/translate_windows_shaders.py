#!/usr/bin/env python3
"""Translate loose NVN SPIR-V modules from the Vulkan shader build into DXIL."""

import argparse
import hashlib
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

# SPIR-V execution model -> SPIRV-Cross stage and DXC profile prefix.
STAGES = {
    0: ('vert', 'vs'), 1: ('tesc', 'hs'), 2: ('tese', 'ds'),
    3: ('geom', 'gs'), 4: ('frag', 'ps'), 5: ('comp', 'cs'),
}


def entry_point(module):
    if len(module) < 20 or len(module) % 4 or module[:4] != b'\x03\x02\x23\x07':
        raise ValueError('invalid little-endian SPIR-V module')
    entries = []
    pos = 20
    while pos < len(module):
        instruction = struct.unpack_from('<I', module, pos)[0]
        words, opcode = instruction >> 16, instruction & 0xffff
        end = pos + words * 4
        if not words or end > len(module):
            raise ValueError('truncated SPIR-V instruction')
        if opcode == 15:  # OpEntryPoint
            if words < 4:
                raise ValueError('truncated SPIR-V entry point')
            model = struct.unpack_from('<I', module, pos + 4)[0]
            name, delimiter, _ = module[pos + 12:end].partition(b'\0')
            if not delimiter or not re.fullmatch(rb'[a-zA-Z_][a-zA-Z0-9_]*', name):
                raise ValueError('unsupported SPIR-V entry point name')
            entries.append((model, name.decode('ascii')))
        pos = end
    if len(entries) != 1 or entries[0][0] not in STAGES:
        raise ValueError('expected one SPIR-V entry point in a supported graphics or compute stage')
    model, name = entries[0]
    return (*STAGES[model], name)


def command(args):
    process = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             encoding='utf-8', errors='replace', check=False)
    if process.returncode:
        raise ValueError(process.stdout.strip() or f'{args[0]} exited with {process.returncode}')


def translate(inputs, output, cross, dxc, model, triangle_pipelines):
    inputs = inputs.resolve()
    output = output.resolve()
    shaders = sorted(inputs.glob('*.spv'))
    if not shaders:
        raise ValueError(f'no .spv modules in {inputs}')
    if output.exists():
        raise ValueError(f'the output directory already exists: {output}')
    output.parent.mkdir(parents=True, exist_ok=True)
    rows = ['# file\tstage\tspirv_sha256\tdxil_sha256']
    with tempfile.TemporaryDirectory(prefix='.dxil-', dir=output.parent) as temp:
        work = Path(temp)
        staged = work / 'library'
        staged.mkdir()
        for source in shaders:
            try:
                if not re.fullmatch(r'[a-zA-Z0-9_-]+', source.stem):
                    raise ValueError('invalid shader filename')
                module = source.read_bytes()
                stage, profile, name = entry_point(module)
                dst = staged / (source.stem + '.dxil')
                hlsl = work / (source.stem + '.hlsl')
                cross_args = [cross, source, '--hlsl', '--shader-model', model.replace('_', ''),
                              '--stage', stage, '--entry', name, '--output', hlsl]
                if triangle_pipelines and stage in ('vert', 'tesc', 'tese', 'geom'):
                    # HLSL compatibility mode lets SPIRV-Cross omit stores to
                    # gl_PerVertex.PointSize, which triangle rasterization ignores.
                    cross_args += ['--hlsl-enable-compat']
                variants = [(dst, cross_args)]
                if stage == 'vert':
                    variants.append((staged / (source.stem + '.lower-left.dxil'),
                                     cross_args + ['--flip-vert-y']))
                for target, args in variants:
                    command(args)
                    command([dxc, '-E', 'main', '-T', f'{profile}_{model}', '-Fo', target, hlsl])
                    dxil = target.read_bytes()
                    if not dxil.startswith(b'DXBC'):
                        raise ValueError('DXC did not produce a DXIL container')
                    rows.append(f'{target.name}\t{profile}\t{hashlib.sha256(module).hexdigest()}\t'
                                f'{hashlib.sha256(dxil).hexdigest()}')
            except (ValueError, OSError) as error:
                raise ValueError(f'{source.name}: {error}') from error
        (staged / 'dxil.tsv').write_text('\n'.join(rows) + '\n', encoding='utf-8', newline='\n')
        os.rename(staged, output)
    return len(shaders)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('spirv_dir', type=Path, help='the spv folder produced with DMSH_VK_LOOSE=1')
    parser.add_argument('output_dir', type=Path, help='new DXIL output folder')
    parser.add_argument('--spirv-cross', default='spirv-cross')
    parser.add_argument('--dxc', default='dxc')
    parser.add_argument('--shader-model', default='6_0', choices=('6_0', '6_1', '6_2'))
    parser.add_argument('--triangle-pipelines', action='store_true', help='allow HLSL lowering of PointSize for triangle pipelines')
    args = parser.parse_args()
    try:
        count = translate(args.spirv_dir, args.output_dir, args.spirv_cross, args.dxc,
                          args.shader_model, args.triangle_pipelines)
    except (ValueError, OSError) as error:
        sys.exit(f'[RED] {error}')
    print(f'Translated {count} SPIR-V modules to DXIL in {args.output_dir}')


if __name__ == '__main__':
    main()
