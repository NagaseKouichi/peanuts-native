"""Exercise NSO rewrite, Windows mapping, ELF relocation, TLS and SVCs end to end."""

import argparse
import hashlib
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

REPO = Path(__file__).resolve().parents[3]


def fixture_text(obj):
    """Read the assembler's single ARM64 COFF section without linking a PE."""
    header = obj.read_bytes()
    machine, count = struct.unpack_from('<HH', header)
    optional = struct.unpack_from('<H', header, 16)[0]
    if machine != 0xaa64 or optional:
        raise ValueError('expected an ARM64 COFF object')
    for n in range(count):
        off = 20 + n * 40
        if header[off:off + 8].rstrip(b'\0') == b'.text':
            size, start = struct.unpack_from('<II', header, off + 16)
            relocations = struct.unpack_from('<H', header, off + 32)[0]
            if relocations or size < 0x2010 or start + size > len(header):
                raise ValueError('fixture text must have all references resolved by the assembler')
            return header[start:start + size]
    raise ValueError('fixture has no text section')


def write_nso(path, binary, bss=0x1000):
    header = bytearray(0x100)
    header[:4] = b'NSO0'
    struct.pack_into('<I', header, 0xc, 0x38)
    struct.pack_into('<I', header, 0x3c, bss)
    header[0x40:0x60] = hashlib.sha256(binary).digest()
    for i, offset in enumerate((0, 0x1000, 0x2000)):
        segment = binary[offset:offset + 0x1000]
        struct.pack_into('<III', header, 0x10 + 0x10 * i, 0x100 + offset, offset, len(segment))
        struct.pack_into('<I', header, 0x60 + 4 * i, len(segment))
        header[0xa0 + 0x20 * i:0xc0 + 0x20 * i] = hashlib.sha256(segment).digest()
    path.write_bytes(header + binary)


def run():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compiler', required=True, type=Path)
    parser.add_argument('--host', required=True, type=Path)
    parser.add_argument('--fixtures-out', type=Path, help='export the verified synthetic linked modules')
    args = parser.parse_args()
    asm = Path(__file__).with_name('nso_fixture.S')
    env = dict(os.environ, DM_REWRITE_J='1')
    with tempfile.TemporaryDirectory(prefix='nxnative-windows-nso-') as temp:
        work = Path(temp)
        obj, nso = (work / name for name in ('fixture.obj', 'fixture.nso'))
        subprocess.run([args.compiler, '-c', asm, '-o', obj], check=True)
        image = fixture_text(obj)
        write_nso(nso, image)

        def rewrite(target, folder, module='fixture'):
            folder.mkdir(exist_ok=True)
            subprocess.run([sys.executable, REPO / 'dm/tools/patch_nso.py', nso, folder,
                            module, '--target', target], env=env, check=True)

        def execute(folder, expected, success=True, extra=(), module='fixture', environment=None):
            process = subprocess.run([args.host, '--run-module', folder / module,
                                      '0x400000', '19200000', *extra], text=True,
                                     stdout=subprocess.PIPE, stderr=subprocess.STDOUT, check=False, env=environment)
            if (process.returncode == 0) != success or expected not in process.stdout:
                raise RuntimeError(f'Status {process.returncode}: {process.stdout}')
            print(process.stdout.strip())

        windows = work / 'windows'
        rewrite('windows', windows)
        execute(windows, 'Windows NSO returned 42')
        step = work / 'frame-step'
        subprocess.run([args.compiler, '-DNSO_FRAME_STEP_TEST', '-c', asm, '-o', obj], check=True)
        write_nso(nso, fixture_text(obj))
        rewrite('windows', step, 'main')
        layout = step / 'main.fixups.tsv'
        original = layout.read_text(encoding='utf-8')
        layout.write_text('# FPS_STATE_OFF\t0x8000\n' + original, encoding='utf-8')
        execute(step, 'Windows NSO returned 42', module='main',
                environment=dict(env, DM_FPS_ELAPSED_STEP='1', DM_FPS_TARGET='60'))
        layout.write_text('# FPS_STATE_OFF\t0x4000\n' + original, encoding='utf-8')
        execute(step, 'Invalid Windows NSO frame step page', success=False, module='main')
        write_nso(nso, image)
        android = work / 'android'
        rewrite('android', android)
        execute(android, 'must be rewritten with --target windows', success=False)

        gates = windows / 'fixture.gates.tsv'
        patched = windows / 'fixture.patched.bin'
        gate_offset = int(gates.read_text(encoding='utf-8').split('\t', 1)[0], 0)
        damaged = bytearray(patched.read_bytes())
        struct.pack_into('<I', damaged, gate_offset, 0xd503201f)
        patched.write_bytes(damaged)
        execute(windows, 'gate is not a breakpoint', success=False)

        write_nso(nso, image, bss=0x7200000)
        front = work / 'front-patches'
        rewrite('windows', front)
        if '# PATCH_OFF\t-' not in (front / 'fixture.fixups.tsv').read_text(encoding='utf-8'):
            raise RuntimeError('Fixture did not exercise the front patch area')
        execute(front, 'Windows NSO returned 42')

        imported = work / 'linked'
        subprocess.run([args.compiler, '-DNSO_IMPORT_TEST', '-c', asm, '-o', obj], check=True)
        write_nso(nso, fixture_text(obj))
        rewrite('windows', imported)
        execute(imported, 'Missing or ambiguous Windows NSO dependency: provider', success=False)
        subprocess.run([args.compiler, '-c', asm.with_name('nso_provider.S'), '-o', obj], check=True)
        write_nso(nso, fixture_text(obj))
        rewrite('windows', imported, 'provider')
        execute(imported, 'Windows NSO returned 43', extra=(imported / 'provider',))
        if args.fixtures_out:
            args.fixtures_out.mkdir(parents=True)
            for module in ('fixture', 'provider'):
                for suffix in ('patched.bin', 'fixups.tsv', 'gates.tsv'):
                    shutil.copyfile(imported / f'{module}.{suffix}', args.fixtures_out / f'{module}.{suffix}')


if __name__ == '__main__':
    run()
