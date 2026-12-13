"""Prepare and start a Windows game from a self-dumped folder or NUP."""

import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import uuid

import horizon_romfs
import romfs

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / 'scripts'))
import pack_dump
sys.path.insert(0, str(REPO / 'dm/games'))
import game


class Tree:
    """Adapt plain and NUP-backed paths to the existing RomFS writer."""

    def walk(self, root):
        base = Path(os.fspath(root))
        for path, directories, files in romfs.os.walk(root):
            relative = Path(path).relative_to(base)
            yield relative.as_posix() if relative.parts else '', sorted(directories), sorted(files)

    def find(self, path, root):
        return root / path

    def file_size(self, path):
        return path.stat().st_size

    def open(self, path):
        return path.open('rb')


def save_json(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=path.parent, mode='w', encoding='utf-8', delete=False) as temporary:
        pending = Path(temporary.name)
        json.dump(value, temporary, indent=2, ensure_ascii=False)
    try:
        pending.replace(path)
    finally:
        pending.unlink(missing_ok=True)


def inspect(source):
    if not (source.is_dir() or source.is_file() and source.suffix.lower() == '.nup'):
        raise ValueError('Select a game dump folder or .nup package')
    if source.is_dir() and (source / 'nsp-direct.tsv').exists():
        raise ValueError('This source requires direct container access. Select a dump with a RomFS folder or a .nup package.')
    app, updates, addons = pack_dump.scan(source)
    title = f'{app:016X}'
    profile = REPO / 'dm/games' / title / 'game.tsv'
    if not profile.is_file():
        raise ValueError(f'{title} has no Peanuts game profile')
    rows = (line.split('\t') for line in profile.read_text(encoding='utf-8').splitlines() if line and not line.startswith('#'))
    values = {row[0]: row[1:] for row in rows}
    return {
        'id': title, 'name': values.get('name', [title])[0], 'versions': [0, *sorted(updates)],
        'modules': ' '.join(values.get('modules', ['main', 'sdk'])).split(), 'dlc_count': len(addons),
        'mode': 'docked' if values.get('op_mode', ['handheld'])[0] in ('console', 'docked') else 'handheld',
    }


def default_work(source, title):
    parent = source if source.is_dir() else source.parent
    return parent / f'{title}-work'


def image(root, destination):
    if not root.is_dir():
        raise ValueError(f'RomFS folder is missing: {root}')
    with destination.open('wb') as output:
        count = horizon_romfs.write_romfs(Tree(), root, output)
    print(f'Packed {count} files into {destination.name}', flush=True)


def extra_addons(source, app):
    selected = Path(source)
    if not selected.is_dir():
        raise ValueError('Select a folder containing the exported DLC title ID folders')
    options = [selected] if re.fullmatch(r'[0-9a-fA-F]{16}', selected.name) else sorted(p for p in selected.iterdir() if p.is_dir())
    addons = {}
    for folder in options:
        if not re.fullmatch(r'[0-9a-fA-F]{16}', folder.name):
            continue
        title = int(folder.name, 16)
        data_for = pack_dump.data_patch_of(folder, title)
        index = pack_dump.dlc_index(data_for or title, app)
        if not 0 < index <= 2000:
            raise ValueError(f'{folder.name} is not DLC for this game')
        addons[(app & ~0xff) + 0x1000 + index] = pack_dump.dlc_romfs(folder)
    if not addons:
        raise ValueError('The DLC folder has no add-on title directories')
    return addons


def build_key(settings):
    return {name: settings.get(name, '') for name in ('source', 'version', 'dlc', 'shaders')}


def build_shaders(staging, source, updates, version, main_fs, exefs, addons, env, shaders):
    if shaders and (shaders / 'dxil.tsv').is_file():
        return
    selection = []
    if not shaders:
        import pack_android

        package = staging / 'split' / 'pkg'
        try:
            profile = pack_android.game.load(env['DM_GAME'])
            args = SimpleNamespace(shader_python=None, pack_ver=version, dlc_count=len(addons))
            pack_android.split_shaders(args, profile, pack_dump.version_dir(source, updates, version),
                                       package, (main_fs, exefs), tuple(addons.values()))
        except pack_android.Error as error:
            raise ValueError(str(error)) from error
        cache = staging / 'vk'
        temp = staging / 'shader-work'
        temp.mkdir()
        jobs = min(8, os.cpu_count() or 1)
        tools = dict(env, DMSH_VK_LOOSE='1', DMSH_VK_ZSTD_LEVEL='3', WORK=str(temp), J=str(jobs))
        tools.update(pack_android.windows_shader_workers(sys.executable, jobs))
        tools.pop('DMSH_VK_ABSENT_FILE', None)
        if pack_android.absent_optional(profile, package, version):
            tools['DMSH_VK_ABSENT_FILE'] = str(package / '_absent.tsv')
        print('Translating game shaders to SPIR-V', flush=True)
        subprocess.run([sys.executable, '-X', 'utf8', str(pack_android.VK_BUILD_WIN), '--target', 'vulkan', str(package),
                        str(cache)], env=tools, check=True)
        shaders = next((folder for folder in cache.rglob('spv') if any(folder.glob('*.spv'))), None)
        if not shaders:
            raise ValueError('The shader build produced no loose SPIR-V files')
        selection = ['--nvn-base-modules']
        pairs = profile.table('shader_pairs.tsv')
        if pairs.is_file():
            selection += ['--shader-pairs', str(pairs)]
        reflection = next(cache.rglob('dmsh_vk.lib'), None)
        if reflection:
            shutil.copy2(reflection, staging / 'dmsh_vk.lib')
    elif not any(shaders.glob('*.spv')):
        raise ValueError('The shader folder has neither dxil.tsv nor loose SPIR-V files')
    print('Translating SPIR-V to DXIL', flush=True)
    subprocess.run([sys.executable, str(REPO / 'scripts/translate_windows_shaders.py'),
                    str(shaders), str(staging / 'dxil'), '--triangle-pipelines', *selection], env=env, check=True)


def prepare(settings, work):
    source = Path(settings['source'])
    info = inspect(source)
    app, updates, addons = pack_dump.scan(source)
    version = int(settings['version'])
    exefs = pack_dump.version_part(source, updates, version, 'exefs')
    main_fs = pack_dump.version_part(source, updates, version, 'romfs')
    if settings.get('dlc'):
        addons.update(extra_addons(settings['dlc'], app))

    shaders = Path(settings['shaders']) if settings.get('shaders') else None
    if shaders and not shaders.is_dir():
        raise ValueError('The configured shader folder does not exist')

    work.mkdir(parents=True, exist_ok=True)
    key = build_key(settings)
    npdm = exefs / 'main.npdm'
    if not npdm.is_file() and version:
        npdm = pack_dump.version_part(source, updates, 0, 'exefs') / 'main.npdm'
    system_resource = 0
    main_stack = 0x100000
    if npdm.is_file():
        with npdm.open('rb') as original:
            header = original.read(0x20)
        if len(header) == 0x20 and header.startswith(b'META'):
            system_resource = int.from_bytes(header[0x14:0x18], 'little')
            main_stack = int.from_bytes(header[0x1c:0x20], 'little') or main_stack
    build_id = uuid.uuid4().hex
    result = work / 'windows-builds' / build_id
    result.parent.mkdir(parents=True, exist_ok=True)
    print(f'Preparing {info["name"]}, version {version}', flush=True)
    env = dict(os.environ, DM_GAME=info['id'])
    with tempfile.TemporaryDirectory(dir=result.parent, prefix='.building-') as temporary:
        staging = Path(temporary) / 'build'
        modules = staging / 'nso'
        modules.mkdir(parents=True)
        names = [name for name in info['modules'] if (exefs / name).is_file()]
        if 'main' not in names or 'sdk' not in names:
            raise ValueError('The selected ExeFS must include main and sdk')
        names = ['main', *(name for name in names if name != 'main')]
        for name in names:
            print(f'Rewriting {name}', flush=True)
            raw = staging / name
            with (exefs / name).open('rb') as original, raw.open('wb') as copy:
                shutil.copyfileobj(original, copy)
            subprocess.run([sys.executable, str(REPO / 'dm/tools/patch_nso.py'), str(raw), str(modules),
                            name, '--target', 'windows'], env=env, check=True)
            raw.unlink()
        image(main_fs, staging / 'romfs.bin')
        if addons:
            (staging / 'dlc').mkdir()
            for title, root in sorted(addons.items()):
                image(root, staging / 'dlc' / f'{title:016X}.bin')
        build_shaders(staging, source, updates, version, main_fs, exefs, addons, env, shaders)
        staging.rename(result)
    save_json(work / 'windows-build.json', {'key': key, 'directory': build_id, 'modules': names,
                                            'id': info['id'], 'dlc_count': len(addons),
                                            'system_resource': system_resource, 'main_stack': main_stack})
    print(f'Prepared {info["name"]} with {len(addons)} add-ons', flush=True)


def supports_realtime(profile, version):
    # The Windows loader checks the actual NSO build and instruction words.
    main = profile.builds().get(f'v{version}', {}).get('main')
    if not main:
        return False
    return (any(row[:2] == [main, 'clock'] for row in profile.values('fps_plan')) and
            any(row[:2] == [main, 'time_step_pair_f32'] and row[-1].startswith('60:')
                for row in profile.values('fps_memory')))


def realtime_versions(title):
    if not title or not (game.find_dir(title) / 'game.tsv').is_file():
        return set()
    profile = game.load(title)
    return {v[1:] for v in profile.builds() if v.startswith('v') and supports_realtime(profile, v[1:])}


# Keep profiling, capture and save paths independent of the playback preset.
REALTIME_DEFAULTS = {
    'DM_HORIZON_REALTIME_FPS': '1', 'DM_HORIZON_WRITE_WATCH': '1',
    'DM_HORIZON_MAIN_SPARE': '1', 'DM_HORIZON_WORKER_SPARE': '1', 'DM_HORIZON_WORKER_POOL': '1',
    'DM_HORIZON_POLL_YIELDS': '1', 'DM_HORIZON_PROGRESS_YIELDS': '1',
    'DM_D3D12_DXGI_VSYNC': '1', 'DM_D3D12_EARLY_SUBMIT': 'adaptive',
    'DM_D3D12_DEFER_PRESENT_COPY': '1', 'DM_D3D12_SEPARATE_PRESENT': '1',
    'DM_D3D12_PIPELINE_CACHE': '1', 'DM_D3D12_PIPELINE_WARMUP': '1',
    'DM_D3D12_INDEPENDENT_PREFETCH': '1', 'DM_D3D12_ASTC_REFILL': '1',
    'DM_D3D12_PLACE_SAMPLED': '1',
    'DM_D3D12_BLOCK_SPARE': '1',
    'DM_D3D12_BLOCK_WINDOW': '1',
    'DM_D3D12_WARM_DECODERS': '1',
    'DM_D3D12_SMALL_ASTC': '1',
    'DM_D3D12_POOL_STORAGE': '1', 'DM_D3D12_POOL_TEXTURE_UPLOADS': '1',
    'DM_D3D12_ASTC_HELPERS': '3', 'DM_D3D12_SPACE_SUBMITS': '1',
    'DM_D3D12_SCAN_PIPELINES': '1', 'DM_D3D12_PREFETCH_COMPUTE': '1',
    'DM_D3D12_BURST_SUBMIT': '1',
    'DM_D3D12_PREDICT_GRAPHICS': '1',
    'DM_D3D12_STARTUP_PIPELINES': '1',
    'DM_D3D12_HISTORY_HELPERS': '1', 'DM_D3D12_PIPELINE_LOOKAHEAD': '1', 'DM_D3D12_REUSE_SAMPLED_VIEWS': '1',
    'DM_D3D12_PREFETCH_ASTC': '7', 'DM_D3D12_PREFETCH_ARRAY_COPIES': '3',
    'DM_D3D12_RETIRE_UPLOADS': '1', 'DM_D3D12_OVERLAP_POOL_RELEASE': '1',
    'DM_D3D12_RETAIN_TARGETS': '2', 'DM_D3D12_REUSE_LAYERED_TARGETS': '1',
    'DM_D3D12_PLACE_TARGETS': '2', 'DM_D3D12_RETAIN_FEEDBACK': '1',
    'DM_D3D12_RETAIN_PACKED': '1',
}


def launch_spec(settings, work, host):
    manifest = work / 'windows-build.json'
    if not manifest.is_file():
        raise ValueError('Prepare the game first')
    build = json.loads(manifest.read_text(encoding='utf-8'))
    if build['key'] != build_key(settings):
        raise ValueError('Game data settings changed. Prepare the game again.')
    if not host.is_file():
        raise ValueError('Select a built Windows ARM64 host in Settings')
    root = work / 'windows-builds' / build['directory']
    save = Path(settings['save']) if settings.get('save') else work / 'windows-save'
    save.mkdir(parents=True, exist_ok=True)
    for kind in ('account', 'device'):
        # A stopped transaction can have moved the committed save aside. The
        # host restores it before accepting requests on that save mount.
        if not (save / f'{kind}.nx-old').exists():
            (save / kind).mkdir(exist_ok=True)
    env = dict(os.environ, DM_GAME=build['id'], DM_HORIZON_ROMFS=str(root / 'romfs.bin'),
               DM_HORIZON_SAVE=str(save), DM_OPMODE='1' if settings.get('mode') == 'docked' else '0')
    for variable, value in {
        'DM_LANG': settings.get('language'), 'DM_FONT_DIR': settings.get('fonts'),
        'DM_HORIZON_SHADER_INFO': settings.get('shader_info') or (root / 'dmsh_vk.lib' if (root / 'dmsh_vk.lib').is_file() else None),
        'DM_HORIZON_DLC': root / 'dlc' if build['dlc_count'] else None,
    }.items():
        if value:
            env[variable] = str(value)
        else:
            env.pop(variable, None)
    env['DM_HORIZON_DXIL'] = str(root / 'dxil' if (root / 'dxil').is_dir() else Path(settings['shaders']))
    profile = game.load(build['id'])
    if settings.get('realtime') and supports_realtime(profile, settings['version']):
        for name, value in REALTIME_DEFAULTS.items():
            env.setdefault(name, value)
    if env.get('DM_D3D12_PIPELINE_CACHE') == '1':
        cache = settings.get('pipeline_cache') or work / 'windows-pipeline-library-v2.bin'
        env.setdefault('DM_D3D12_PIPELINE_CACHE_FILE', str(cache))
    env.pop('DM_HORIZON_FPS_PLAN', None)
    env.pop('DM_HORIZON_FPS_MEMORY', None)
    if env.get('DM_HORIZON_REALTIME_FPS') == '1':
        plan = profile.values('fps_plan')
        memory = profile.values('fps_memory')
        if not plan or not memory:
            raise ValueError('No reviewed real-time frame clock for this game')
        env['DM_HORIZON_FPS_PLAN'] = ';'.join(','.join(row) for row in plan)
        env['DM_HORIZON_FPS_MEMORY'] = ';'.join(','.join(row) for row in memory)
    alias = profile.int('mem_alias')
    stack = profile.int('mem_stack')
    heap = profile.int('mem_reserve') - 0x10000000 - alias - stack
    display_version = profile.builds().get(f'v{settings["version"]}', {}).get('display', '')
    env.update(DM_HORIZON_ALIAS_SIZE=hex(alias), DM_HORIZON_STACK_SIZE=hex(stack),
               DM_HORIZON_APP_POOL=hex(profile.int('app_pool')),
               DM_HORIZON_SYSTEM_RESOURCE=hex(build.get('system_resource', 0)),
               DM_HORIZON_MAIN_STACK=hex(build.get('main_stack', 0x100000)),
               DM_HORIZON_STDALLOC_CAP=hex(int(profile.get('stdalloc_cap', '0'), 0)),
               DM_HORIZON_DISPLAY_VERSION=display_version,
               DM_HORIZON_PROGRAM_ID=hex(int(profile.get('program_id', build['id']), 16)))
    frequency = '31250000' if build['id'].startswith('04') else '19200000'
    main, *dependencies = (str(root / 'nso' / name) for name in build['modules'])
    return [str(host), '--run-game', main, hex(heap), frequency, *dependencies], env


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('command', choices=('prepare', 'launch'))
    parser.add_argument('settings', type=Path)
    parser.add_argument('work', type=Path)
    parser.add_argument('--host', type=Path)
    args = parser.parse_args()
    try:
        settings = json.loads(args.settings.read_text(encoding='utf-8'))
        if args.command == 'prepare':
            prepare(settings, args.work)
        else:
            if not args.host:
                raise ValueError('--host is required when launching')
            command, env = launch_spec(settings, args.work, args.host)
            return subprocess.run(command, env=env).returncode
    except (OSError, ValueError, pack_dump.Error, subprocess.CalledProcessError) as error:
        parser.exit(1, f'[RED] {error}\n')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
