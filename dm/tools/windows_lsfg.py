"""Compile the user's own LSFG resources locally. No DLL code is executed."""
import hashlib
from pathlib import Path
import shutil
import subprocess
import tempfile

SHADERS = (255, 256, *range(280, 303))
OPTIONS = {'mult': (2, 3, 4), 'flow': (0, 25, 50, 75, 100), 'target': (0, 60, 90, 120)}


def prepare(source, work, host):
    if not source.is_file():
        raise ValueError('Choose Lossless.dll on the Frame generation tab.')
    if source.stat().st_size > 256 * 1024 * 1024:
        raise ValueError('Selected file is too large for the LSFG resource reader.')
    data = source.read_bytes()
    root = work / 'lsfg-dxil'
    cache = root / ('v1-' + hashlib.sha256(data).hexdigest())

    def valid():
        for i in SHADERS:
            item = cache / f'{i}.dxil'
            if not item.is_file():
                return False
            with item.open('rb') as stream:
                if stream.read(4) != b'DXBC':
                    return False
        return True

    if valid():
        return cache
    reader = host.resolve().with_name('lsfg-extract.exe')
    tools = Path(tempfile.gettempdir()) / 'banana-native-windows-shadertools'
    cross = shutil.which('spirv-cross') or tools / 'spirv-cross.exe'
    dxc = shutil.which('dxc') or tools / 'dxc-portable/bin/arm64/dxc.exe'
    for tool in (reader, cross, dxc):
        if not Path(tool).is_file():
            raise ValueError(f'LSFG setup requires {tool}')
    print('Compiling LSFG compute shaders...', flush=True)
    root.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=root) as stage:
        def run(*args):
            result = subprocess.run(args, cwd=stage, capture_output=True, text=True, errors='replace')
            if result.returncode:
                raise ValueError(f'LSFG {Path(args[0]).name} failed: {(result.stderr or result.stdout)[:800]}')

        (Path(stage) / 'input.dll').write_bytes(data)
        run(reader)
        out = Path(stage) / 'dxil'
        out.mkdir()
        for i in SHADERS:
            run(cross, f'{i}.spv', '--hlsl', '--shader-model', '62', '--output', 'kernel.hlsl')
            run(dxc, '-E', 'main', '-T', 'cs_6_2', '-Fo', f'dxil/{i}.dxil', 'kernel.hlsl')
        try:
            if cache.is_dir():
                # Repair only our named files. Other files in the directory
                # may belong to the user or another launcher instance.
                for i in SHADERS:
                    (out / f'{i}.dxil').replace(cache / f'{i}.dxil')
            else:
                out.rename(cache)
        except OSError:
            if not valid():
                raise
    return cache


def configure(env, settings, work, host):
    for key in list(env):
        if key.startswith('DM_LSFG_'):
            del env[key]
    mode = settings.get('frame_generation')
    if mode not in ('LSFG', 'Hexagon HVX (experimental)'):
        return
    for key, choices in OPTIONS.items():
        value = settings.get('lsfg_' + key, choices[0])
        if type(value) is not int or value not in choices:
            raise ValueError(f'Invalid LSFG {key}')
        env['DM_LSFG_' + key.upper()] = str(value)
    env['DM_LSFG_DYNAMIC'] = '1' if settings.get('lsfg_dynamic', True) is True else '0'
    if mode == 'Hexagon HVX (experimental)':
        from windows_library import hexagon_available
        if not hexagon_available(host):
            raise ValueError('Hexagon frame generation requires the v68 host and SC8280X FastRPC driver.')
        if settings.get('upscaler') == 'hexagon':
            raise ValueError('Select a GPU upscaler or turn off upscaling before enabling Hexagon frame generation.')
        env['ADSP_LIBRARY_PATH'] = str(host.resolve().parent)
        env['DM_LSFG_HVX'] = '1'
        return
    env['DM_LSFG_PATH'] = str(prepare(Path(settings.get('lsfg_dll', '')), work, host).resolve())
