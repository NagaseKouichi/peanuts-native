"""Prepare and start a Windows game from local dumps, archives or NUP packages."""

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
import windows_import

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
    return profile_info(f'{app:016X}', updates, len(addons))


def profile_info(title, updates, addon_count):
    profile = REPO / 'dm/games' / title / 'game.tsv'
    if not profile.is_file():
        raise ValueError(f'{title} has no Peanuts game profile')
    rows = [line.split('\t') for line in profile.read_text(encoding='utf-8').splitlines() if line and not line.startswith('#')]
    values = {row[0]: row[1:] for row in rows}
    versions = [0, *sorted(updates)]
    native = ['windows_d3d12_preset', f'v{versions[-1]}', 'native_view'] in rows
    return {
        'id': title, 'name': values.get('name', [title])[0], 'versions': versions,
        'modules': ' '.join(values.get('modules', ['main', 'sdk'])).split(), 'dlc_count': addon_count,
        'mode': 'docked' if native or values.get('op_mode', ['handheld'])[0] in ('console', 'docked') else 'handheld',
    }


def inspect_archives(paths, console, host=None):
    return profile_info(*windows_import.archive_info(paths, console, host))


def default_work(source, title):
    parent = source if source.is_dir() else source.parent
    return parent / f'{title}-work'


def image(root, destination):
    if not root.is_dir():
        raise ValueError(f'RomFS folder is missing: {root}')
    # Resolve the package once. Reopening each virtual path through pathlib
    # repeats package stat and selector lookup for both size and content.
    package = horizon_romfs.nup.resolve(root)
    with destination.open('wb') as output:
        count = horizon_romfs.write_romfs(*(package or (Tree(), root)), output)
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
    key = {name: settings.get(name, '') for name in ('source', 'version', 'dlc', 'shaders')}
    if settings.get('archives'):
        key['archives'] = [windows_import.file_identity(Path(path)) for path in settings['archives']]
    return key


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
        for build, key in profile.values('windows_feedback_tiles'):
            if build == f'v{version}':
                selection += ['--feedback-tiles', key]
        for build, key, extents in profile.values('windows_gather_extents'):
            if build == f'v{version}':
                selection += ['--gather-extents', key, extents]
        for build, *spec in profile.values('windows_affine_instances'):
            if build == f'v{version}':
                selection += ['--affine-instances', *spec]
        for build, *spec in profile.values('windows_integer_filter'):
            if build == f'v{version}':
                selection += ['--integer-filter', *spec]
        pairs = profile.table('shader_pairs.tsv')
        if pairs.is_file():
            selection += ['--shader-pairs', str(pairs)]
        reflection = next(cache.rglob('dmsh_vk.lib'), None)
        if reflection:
            shutil.copy2(reflection, staging / 'dmsh_vk.lib')
    elif not any(shaders.glob('*.spv')):
        raise ValueError('The shader folder has neither dxil.tsv nor loose SPIR-V files')
    print('Translating SPIR-V to DXIL', flush=True)
    subprocess.run([sys.executable, '-X', 'utf8', str(REPO / 'scripts/translate_windows_shaders.py'),
                    str(shaders), str(staging / 'dxil'), '--triangle-pipelines', *selection], env=env, check=True)


def prepare(settings, work, console=None, host=None):
    key = build_key(settings)
    source = Path(settings['source'])
    if settings.get('archives'):
        title = settings['id']

        def validate(package):
            info = inspect(package)
            if info['id'] != title or int(settings['version']) not in info['versions']:
                raise ValueError('The imported package does not contain the selected game and version.')

        source = windows_import.package_archives(
            [Path(p) for p in settings['archives']], key['archives'], title, work, console or {}, host, validate)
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
    if not shaders or not (shaders / 'dxil.tsv').is_file():
        needed = [name for name in ('spirv-cross', 'dxc') if not shutil.which(name)]
        if not shaders and not (os.environ.get('SPIRV_VAL') or shutil.which('spirv-val')):
            needed.append('spirv-val')
        if needed:
            raise ValueError(f'Add the required shader tools to PATH before preparing this game: {", ".join(needed)}')

    work.mkdir(parents=True, exist_ok=True)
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
            subprocess.run([sys.executable, '-X', 'utf8', str(REPO / 'dm/tools/patch_nso.py'), str(raw), str(modules),
                            name, '--target', 'windows'], env=env, check=True)
            raw.unlink()
        image(main_fs, staging / 'romfs.bin')
        if addons:
            (staging / 'dlc').mkdir()
            for title, root in sorted(addons.items()):
                image(root, staging / 'dlc' / f'{title:016X}.bin')
        build_shaders(staging, source, updates, version, main_fs, exefs, addons, env, shaders)
        if build_key(settings) != key:
            raise ValueError('The game inputs changed during preparation.')
        staging.rename(result)
    save_json(work / 'windows-build.json', {'key': key, 'directory': build_id, 'modules': names,
                                            'id': info['id'], 'dlc_count': len(addons),
                                            'system_resource': system_resource, 'main_stack': main_stack})
    print(f'Prepared {info["name"]} with {len(addons)} add-ons', flush=True)


def prepared(settings, work):
    manifest = work / 'windows-build.json'
    if not manifest.is_file():
        return False
    try:
        build = json.loads(manifest.read_text(encoding='utf-8'))
        if build['key'] != build_key(settings):
            return False
        root = work / 'windows-builds' / build['directory']
        dxil = root / 'dxil' if (root / 'dxil').is_dir() else Path(settings.get('shaders') or '.')
        return ((root / 'romfs.bin').is_file() and (dxil / 'dxil.tsv').is_file()
                and all((root / 'nso' / f'{name}.patched.bin').is_file() and
                        (root / 'nso' / f'{name}.fixups.tsv').is_file() for name in build['modules']))
    except (KeyError, TypeError, ValueError):
        return False


def launch(settings, work, host, console=None):
    if not host.is_file():
        raise ValueError('Select a built Windows ARM64 host in Settings.')
    if not prepared(settings, work):
        prepare(settings, work, console, host)
        if not prepared(settings, work):
            raise ValueError('Preparation did not produce the required Windows data and DXIL shaders.')
    if not settings.get('fonts'):
        fonts = windows_import.firmware_fonts(console or {}, work, host)
        if fonts:
            settings = dict(settings, fonts=str(fonts))
    command, env = launch_spec(settings, work, host)
    env.pop('NX_KEYS', None)

    def start():
        print('Starting game', flush=True)
        return subprocess.run(command, env=env).returncode

    if settings.get('cloud', {}).get('enabled') and settings.get('cloud_sync', True):
        import windows_cloud
        try:
            cloud = cloud_session(settings, env)
        except Exception as error:
            windows_cloud.announce(windows_cloud.safe_error(error))
            return 73
        return windows_cloud.run_game(cloud, start)
    return start()


def cloud_session(settings, env):
    from windows_cloud import Cloud
    return Cloud(settings['cloud'], env['DM_GAME'], settings['version'],
                 env['DM_HORIZON_SAVE_MAIN'], env['DM_HORIZON_DEVICE_ONLY'] == '1',
                 settings['cloud_state'], save_json)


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
    'DM_D3D12_HISTORY_HELPERS': '1', 'DM_D3D12_REUSE_SAMPLED_VIEWS': '1',
    'DM_D3D12_PREFETCH_ASTC': '7', 'DM_D3D12_PREFETCH_ARRAY_COPIES': '3',
    'DM_D3D12_RETIRE_UPLOADS': '1', 'DM_D3D12_OVERLAP_POOL_RELEASE': '1',
    'DM_D3D12_RETAIN_TARGETS': '2', 'DM_D3D12_REUSE_LAYERED_TARGETS': '1',
    'DM_D3D12_PLACE_TARGETS': '2', 'DM_D3D12_RETAIN_FEEDBACK': '1',
    'DM_D3D12_RETAIN_PACKED': '1',
}

# This preset keeps the guest's own clock and uses the existing D3D12 work queues.
D3D12_PIPELINED_KEYS = (
    'DM_D3D12_REUSE_SAMPLED_VIEWS', 'DM_D3D12_RETAIN_PACKED', 'DM_D3D12_POOL_TEXTURE_UPLOADS',
    'DM_D3D12_DEFER_PRESENT_COPY', 'DM_D3D12_SEPARATE_PRESENT', 'DM_D3D12_EARLY_SUBMIT',
    'DM_D3D12_BURST_SUBMIT', 'DM_D3D12_OVERLAP_POOL_RELEASE',
    'DM_D3D12_POOL_STORAGE', 'DM_D3D12_PLACE_TARGETS', 'DM_D3D12_HISTORY_HELPERS',
    'DM_D3D12_PREDICT_GRAPHICS', 'DM_D3D12_SCAN_PIPELINES', 'DM_D3D12_PREFETCH_COMPUTE',
)
D3D12_PIPELINED_DEFAULTS = {
    **{name: REALTIME_DEFAULTS[name] for name in D3D12_PIPELINED_KEYS},
    'DM_D3D12_POOL_SAMPLED_SLICES': '1',
    'DM_D3D12_RETIRE_UPLOADS': '2',
}

D3D12_DENSE_DEFAULTS = {
    **D3D12_PIPELINED_DEFAULTS,
    'DM_HORIZON_MAIN_SPARE': '1', 'DM_HORIZON_WORKER_SPARE': '1', 'DM_HORIZON_WORKER_POOL': '1',
    'DM_HORIZON_WRITE_WATCH': '1', 'DM_D3D12_WATCH_INPUTS': '1',
    'DM_D3D12_PLACE_SAMPLED': '1',
    'DM_D3D12_RETAIN_SAMPLED_VIEWS': '1',
    'DM_D3D12_RETAIN_TARGETS': '2', 'DM_D3D12_REUSE_LAYERED_TARGETS': '1',
    'DM_D3D12_RETAIN_FEEDBACK': '1', 'DM_D3D12_RETAIN_PACKED': '2',
    'DM_D3D12_GROUP_FEEDBACK': '1', 'DM_D3D12_GPU_PREDICATION': '1',
    'DM_D3D12_PREDICATE_FEEDBACK': '1',
    'DM_D3D12_PROJECT_POSITIONS': '1',
    'DM_D3D12_SPLIT_STORAGE_COPY': '1',
    'DM_D3D12_MAPPED_STORAGE': '1',
    'DM_D3D12_CACHE_GUEST_PAGES': '1',
    'DM_D3D12_MATCH_FEEDBACK_LAYOUT': '1',
    'DM_D3D12_OVERLAP_REGISTRATION': '1',
    'DM_D3D12_EARLY_SUBMIT': 'adaptive6', 'DM_D3D12_SPACE_SUBMITS': '1',
    'DM_D3D12_BURST_SUBMIT': '0',
}


def resolution_modes(title):
    if not title:
        return {}
    try:
        profile = game.load(title)
    except (OSError, ValueError, SystemExit):
        return {}
    return profile_resolutions(profile)


def profile_resolutions(profile):
    choices = {}
    for revision, mode, label, scale in profile.values('windows_resolution'):
        choices.setdefault((revision, mode), {})[label] = scale
    return choices


def fixed_view_main(root, settings, title, version, profile):
    """Upgrade the main module of an older prepared pack without rebuilding shaders or RomFS."""
    old = root / 'nso' / 'main.fixups.tsv'
    expected = profile.builds().get(version, {}).get('main')

    def ready(path):
        if not path.is_file() or not expected:
            return False
        lines = path.read_text(encoding='utf-8').splitlines()
        return '# FIXED_VIEW\t1' in lines and f'# BUILD_ID\t{expected}' in lines

    if ready(old):
        return old.parent / 'main'
    destination = root / 'fixed-view-nso'
    if not ready(destination / 'main.fixups.tsv'):
        source = Path(settings['source'])
        if settings.get('archives'):
            digest = windows_import.fingerprint(build_key(settings)['archives'])
            source = root.parent.parent / 'windows-imports' / f'{title}-{digest}.nup'
        if not source.exists() or not expected:
            raise ValueError('Prepare the game again to enable fixed resolution.')
        app, updates, _ = pack_dump.scan(source)
        if app != int(title, 16):
            raise ValueError('The selected source does not match this game.')
        exefs = pack_dump.version_part(source, updates, int(settings['version']), 'exefs')
        print('Updating the main module for fixed resolution...', flush=True)
        with tempfile.TemporaryDirectory(dir=root) as temporary:
            raw = Path(temporary) / 'main'
            with (exefs / 'main').open('rb') as original, raw.open('wb') as copy:
                shutil.copyfileobj(original, copy)
            staged = raw.parent / 'nso'
            staged.mkdir()
            subprocess.run([sys.executable, '-X', 'utf8', str(REPO / 'dm/tools/patch_nso.py'), str(raw),
                            str(staged), 'main', '--target', 'windows'], env=dict(os.environ, DM_GAME=title), check=True)
            if not ready(staged / 'main.fixups.tsv'):
                raise ValueError('The selected build does not support fixed resolution.')
            staged.rename(destination)
    return destination / 'main'


def fsr3_display_modes(title, *, scene=True):
    if not title:
        return set()
    try:
        profile = game.load(title)
    except (OSError, ValueError, SystemExit):
        return set()
    modes = {tuple(row) for row in profile.values('windows_fsr3') if len(row) == 2}
    if not scene:
        modes.difference_update(tuple(row[:2]) for row in profile.values('windows_fsr3_scene'))
    return modes


def sgsr2_display_modes(title):
    if not title:
        return set()
    try:
        profile = game.load(title)
    except (OSError, ValueError, SystemExit):
        return set()
    modes = {tuple(row) for row in profile.values('windows_fsr3') if len(row) == 2}
    return modes.intersection(tuple(row[:2]) for row in profile.values('windows_fsr3_scene') if len(row) == 9)


def temporal_capabilities(host):
    try:
        result = subprocess.run([str(host), '--fsr3-capability'], capture_output=True, timeout=8,
                                creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        lines = result.stdout.splitlines() if result.returncode == 0 else []
        return (b'FSR 3.1 supported' in lines, b'FSR 3.1 scene camera supported' in lines,
                b'SGSR 2 scene camera supported' in lines)
    except (OSError, subprocess.TimeoutExpired):
        return False, False, False


def fsr3_capabilities(host):
    return temporal_capabilities(host)[:2]


def probe_fsr3(host, *, scene=False):
    supported, camera = fsr3_capabilities(host)
    return supported and (not scene or camera)


def upscale_sharpening(settings):
    value = settings.get('upscale_sharpening')
    if isinstance(value, bool):
        return value
    # Earlier FSR 1 builds stored the RCAS toggle as a quality preset.
    return settings.get('upscaler') != 'fsr1' or settings.get('upscale_quality') != 'performance'


def hexagon_available(host):
    """Only offer the v68 module on a host with the matching FastRPC service."""
    if os.name != 'nt' or not Path(host).name or not (Path(host).parent / 'libpeanuts_sr_skel.so').is_file():
        return False
    import winreg
    try:
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r'SYSTEM\CurrentControlSet\Services\qcadsprpc') as key:
            image, _ = winreg.QueryValueEx(key, 'ImagePath')
            return Path(image).name.lower() == 'qcadsprpc8280.sys'
    except OSError:
        return False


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
    upscaler = settings.get('upscaler', 'off')
    profile = game.load(build['id'])
    version = f"v{settings['version']}"
    scene = next((row for row in profile.values('windows_fsr3_scene')
                  if len(row) == 9 and row[:2] == [version, settings.get('mode', 'handheld')]), None)
    options = profile_resolutions(profile).get((version, settings.get('mode', 'handheld')), {})
    resolution = settings.get('resolution', next(iter(options), None))
    fixed = options.get(resolution) if settings.get('dynamic_resolution') is False else None
    if fixed == 'native' and scene and upscaler in ('fsr3', 'sgsr2'):
        upscaler = 'off'
    if upscaler == 'sgsr2':
        if not scene or (version, settings.get('mode', 'handheld')) not in sgsr2_display_modes(build['id']) or not temporal_capabilities(host)[2]:
            print('SGSR 2 scene reconstruction unavailable. Using FSR 1.', flush=True)
            upscaler = 'fsr1'
    if upscaler == 'fsr3':
        if (version, settings.get('mode', 'handheld')) not in fsr3_display_modes(build['id']):
            upscaler = 'fsr1'
        elif not (probe_fsr3(host, scene=True) if scene else probe_fsr3(host)):
            print('FSR 3.1 is unavailable on this device. Using FSR 1.', flush=True)
            upscaler = 'fsr1'
    quality = settings.get('upscale_quality', 'quality')
    if upscaler not in ('fsr3', 'sgsr2') or quality not in ('quality', 'balanced', 'performance'):
        quality = 'quality'
    env = dict(os.environ, DM_GAME=build['id'], DM_HORIZON_ROMFS=str(root / 'romfs.bin'),
               DM_HORIZON_SAVE=str(save), DM_OPMODE='1' if settings.get('mode') == 'docked' else '0',
               DM_WINDOWS_BORDERLESS='1' if settings.get('display_mode') == 'borderless' else '0',
               DM_WINDOWS_SHOW_FPS='1' if settings.get('show_fps') is True else '0',
               DM_WINDOWS_UPSCALER=upscaler if upscaler in ('fsr1', 'fsr3', 'sgsr', 'sgsr2', 'hexagon') else 'off',
               DM_WINDOWS_UPSCALE_QUALITY=quality, DM_WINDOWS_UPSCALE_SHARPENING=str(int(upscale_sharpening(settings))))
    for variable, value in {
        'DM_LANG': settings.get('language'), 'DM_FONT_DIR': settings.get('fonts'),
        'DM_HORIZON_SHADER_INFO': settings.get('shader_info') or (root / 'dmsh_vk.lib' if (root / 'dmsh_vk.lib').is_file() else None),
        'DM_HORIZON_DLC': root / 'dlc' if build['dlc_count'] else None,
    }.items():
        if value:
            env[variable] = str(value)
        else:
            env.pop(variable, None)
    if settings.get('dxil_override'):
        dxil = Path(settings['dxil_override'])
        if not (dxil / 'dxil.tsv').is_file():
            raise ValueError('The DXIL override must contain dxil.tsv')
    else:
        dxil = root / 'dxil' if (root / 'dxil').is_dir() else Path(settings['shaders'])
    env['DM_HORIZON_DXIL'] = str(dxil)
    if profile.get('fps_step_elapsed', '0') == '1':
        env.setdefault('DM_FPS_ELAPSED_STEP', '1')
        env.setdefault('DM_FPS_TARGET', profile.get('fps_target', '0'))
    engine_limits = [row for row in profile.values('fps_lock')
                     if len(row) == 6 and row[1] == 'extra_vsyncs_u8' and row[2].startswith('@')]
    if engine_limits:
        env['DM_FPS_LOCK_ROWS'] = ';'.join(','.join(row) for row in engine_limits)
        env.setdefault('DM_FPS_TARGET', profile.get('fps_target', '0'))
    presets = profile.values('windows_d3d12_preset')
    main_override = None
    fixups = root / 'nso' / 'main.fixups.tsv'
    default_native = [version, 'native_view'] in presets and env['DM_OPMODE'] == '1'
    native_view = ((default_native or fixed == 'native') and fixups.is_file() and
                   '# NATIVE_VIEW\t1' in fixups.read_text(encoding='utf-8').splitlines())
    if upscaler == 'hexagon':
        if not hexagon_available(host):
            raise ValueError('Hexagon SR requires the SC8280X FastRPC driver and the v68 module beside the host')
        env['ADSP_LIBRARY_PATH'] = str(host.resolve().parent)
    env.pop('DM_D3D12_FSR3_SCENE', None)
    env.pop('DM_D3D12_FSR1_SCENE', None)
    env.pop('DM_D3D12_FPS_SCENE', None)
    if scene and (upscaler in ('fsr1', 'fsr3', 'sgsr', 'sgsr2', 'hexagon') or settings.get('show_fps')) and fixed != 'native':
        # Observe the same profiled resolve when the game handles its own scaling.
        key = {'sgsr2': 'DM_D3D12_FSR3_SCENE', 'fsr3': 'DM_D3D12_FSR3_SCENE', 'fsr1': 'DM_D3D12_FSR1_SCENE',
               'sgsr': 'DM_D3D12_FSR1_SCENE', 'hexagon': 'DM_D3D12_FSR1_SCENE'}.get(upscaler, 'DM_D3D12_FPS_SCENE')
        env[key] = '/'.join(scene[2:4]) + ',' + '/'.join(scene[4:6])
        for direct in profile.values('windows_fsr3_direct'):
            if len(direct) == 4 and direct[:2] == scene[:2]:
                env[key] += ',' + '/'.join(direct[2:])
        if upscaler in ('fsr3', 'sgsr2'):
            env['DM_RENDER_SCALE'] = scene[6 + ('quality', 'balanced', 'performance').index(quality)]
    if fixed:
        # Existing native-view packs can already draw at the display size.
        # Only rebuild older stubs when fractional fixed scaling is requested
        # or the original package lacks native-view support entirely.
        if fixed.startswith('fixed:') or (fixed == 'native' and not native_view):
            main_override = fixed_view_main(root, settings, build['id'], version, profile)
        env['DM_RENDER_SCALE'] = fixed
    elif options and settings.get('dynamic_resolution') is True and upscaler not in ('fsr3', 'sgsr2'):
        env['DM_RENDER_SCALE'] = '1'
    if default_native:
        if native_view:
            env.setdefault('DM_RENDER_SCALE', 'native')
        elif 'DM_RENDER_SCALE' not in env:
            print('Prepare the game again to enable native scene resolution.', flush=True)
    if [version, 'pipelined'] in presets:
        defaults = D3D12_DENSE_DEFAULTS if [version, 'dense'] in presets else D3D12_PIPELINED_DEFAULTS
        for name, value in defaults.items():
            env.setdefault(name, value)
        # Scheduling uses draw counts. Keep attachment-specific substitutions
        # below restricted to the exact dimensions they were validated on.
        schedule_scene = env.get('DM_RENDER_SCALE') == 'native' or (
            options and (fixed or settings.get('dynamic_resolution') is True or upscaler in ('fsr3', 'sgsr2')))
        if defaults is D3D12_DENSE_DEFAULTS and schedule_scene:
            env.setdefault('DM_D3D12_OVERLAP_PRESENT', '1')
        if (env.get('DM_RENDER_SCALE') == 'native' and env.get('DM_D3D12_PREDICATE_FEEDBACK') == '1'
                and any(build == version for build, _ in profile.values('windows_feedback_tiles'))):
            env.setdefault('DM_D3D12_FEEDBACK_TILES', '1')
        if env.get('DM_RENDER_SCALE') == 'native' and env.get('DM_D3D12_PREDICATE_FEEDBACK') == '1':
            for revision, vertex, fragment in profile.values('windows_feedback_visibility'):
                if revision == version and all(re.fullmatch('[0-9a-f]{16}', key) for key in (vertex, fragment)):
                    env.setdefault('DM_D3D12_FEEDBACK_VISIBILITY', f'{vertex} {fragment}')
                    break
        if (env.get('DM_RENDER_SCALE') == 'native' and env.get('DM_D3D12_PROJECT_POSITIONS') == '1'
                and env.get('DM_D3D12_WATCH_INPUTS') == '1'):
            for revision, vertex, fragment in profile.values('windows_feedback_triangle'):
                if revision == version and all(re.fullmatch('[0-9a-f]{16}', key) for key in (vertex, fragment)):
                    env.setdefault('DM_D3D12_FEEDBACK_TRIANGLE', f'{vertex} {fragment}')
                    break
            if env.get('DM_D3D12_FEEDBACK_TRIANGLE', '0') != '0':
                for revision, vertex, fragment in profile.values('windows_feedback_triangle_xyz'):
                    if revision == version and all(re.fullmatch('[0-9a-f]{16}', key) for key in (vertex, fragment)):
                        env.setdefault('DM_D3D12_FEEDBACK_TRIANGLE_XYZ', f'{vertex} {fragment}')
                        break
        if schedule_scene and env.get('DM_D3D12_EARLY_SUBMIT') == 'adaptive6':
            plans = [row[1:] for row in profile.values('windows_submit_draws') if row[0] == version]
            if plans and all(len(plan) == 7 for plan in plans):
                schedule = ' '.join(value for plan in plans for value in plan)
                if env.setdefault('DM_D3D12_SUBMIT_DRAWS', schedule) == schedule:
                    env.setdefault('DM_D3D12_PREFIX_PROGRESS', '1')
        if [version, 'async_game'] in presets:
            env.setdefault('DM_D3D12_ASYNC_GAME', '1')
    for version, microseconds in profile.values('windows_mutex_spin_us'):
        if version == f"v{settings['version']}":
            env.setdefault('DM_HORIZON_MUTEX_SPIN_US', microseconds)
    if settings.get('realtime') and supports_realtime(profile, settings['version']):
        for name, value in REALTIME_DEFAULTS.items():
            env.setdefault(name, value)
    if env.setdefault('DM_D3D12_PIPELINE_CACHE', '1') == '1':
        choice = settings.get('pipeline_mode', 'full')
        mode = env.setdefault('DM_D3D12_STARTUP_PIPELINES', choice if choice in (
            'full', 'history', 'background', 'off') else 'full')
        env.setdefault('DM_D3D12_PIPELINE_WARMUP', '1')
        env.setdefault('DM_D3D12_PIPELINE_LOOKAHEAD', '0' if mode == 'off' else '1')
        if mode == 'off':
            for option in ('SCAN_PIPELINES', 'PREFETCH_COMPUTE', 'PREDICT_GRAPHICS'):
                env['DM_D3D12_' + option] = '0'
        if mode in ('full', 'background'):
            env['DM_D3D12_PROFILE_DIR'] = str(profile.dir.resolve())
            # Invalidate candidate metadata when the game, translation or source tables change.
            files = (dxil / 'dxil.tsv', profile.table('pso_manifest.tsv'), profile.table('shader_pairs.tsv'))
            stamps = [p.stat().st_mtime_ns if p.is_file() else 0 for p in files]
            env['DM_D3D12_SEED_VERSION'] = '-'.join(map(str, (build['id'], settings['version'], *stamps)))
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
    # Save headers are build-specific. Verify the module actually being run,
    # including a fixed-view override, before passing any field offsets.
    env.pop('DM_WINDOWS_SAVE_CALENDAR', None)
    calendars = profile.values('windows_save_calendar')
    if calendars:
        expected = profile.builds().get(f'v{settings["version"]}', {}).get('main')
        metadata = Path(main_override or main).with_suffix('.fixups.tsv')
        if expected and metadata.is_file():
            with metadata.open(encoding='utf-8') as stream:
                actual = next((line.rstrip() for line in stream if line.startswith('# BUILD_ID\t')), '')
            if actual == f'# BUILD_ID\t{expected}':
                for revision, *fields in calendars:
                    if revision == expected and len(fields) == 8:
                        env['DM_WINDOWS_SAVE_CALENDAR'] = ' '.join(fields)
                        break
    import windows_lsfg
    windows_lsfg.configure(env, settings, work, host)
    env.pop('DM_HORIZON_SAVE_MAIN', None)
    env.pop('DM_HORIZON_DEVICE_ONLY', None)
    if settings.get('save_root') or settings.get('save_override'):
        import windows_saves
        path, only = windows_saves.prepare(settings, work, build['id'],
            Path(main_override or main).with_suffix('.patched.bin'), host, save_json)
        if not save.is_dir():
            save = work / 'windows-save'
            save.mkdir(exist_ok=True)
        env['DM_HORIZON_SAVE'] = str(save)
        env['DM_HORIZON_SAVE_MAIN'] = str(path)
        env['DM_HORIZON_DEVICE_ONLY'] = '1' if only else '0'
        print(f'Save folder: {path}', flush=True)
    else:
        # Older command-line clients and isolated test runners supply a
        # Windows container, not a global saves folder.
        save.mkdir(parents=True, exist_ok=True)
        for kind in ('account', 'device'):
            if not (save / f'{kind}.nx-old').exists():
                (save / kind).mkdir(exist_ok=True)
    return [str(host), '--run-game', str(main_override or main), hex(heap), frequency, *dependencies], env


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('command', choices=('prepare', 'launch'))
    parser.add_argument('settings', help='settings file, or - for a launcher request on stdin')
    parser.add_argument('work', type=Path)
    parser.add_argument('--host', type=Path)
    args = parser.parse_args()
    try:
        request = json.load(sys.stdin) if args.settings == '-' else json.loads(Path(args.settings).read_text(encoding='utf-8'))
        settings = request.get('game', request)
        console = request.get('console', {})
        if args.command == 'prepare':
            prepare(settings, args.work, console, args.host)
            if not settings.get('fonts'):
                windows_import.firmware_fonts(console, args.work, args.host)
        else:
            if not args.host:
                raise ValueError('--host is required when launching')
            return launch(settings, args.work, args.host, console)
    except (OSError, ValueError, pack_dump.Error, subprocess.CalledProcessError) as error:
        parser.exit(1, f'[RED] {error}\n')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
