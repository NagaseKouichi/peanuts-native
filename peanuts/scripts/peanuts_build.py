#!/usr/bin/env python3
# Peanuts Native in one command: game files -> a .nup -> a pack for the Android app -> (with --push) the phone.
#   .nsp / .xci files      nximport_cli (dm/peanuts/import, built here with cmake when it is missing or older than its sources) makes the .nup
#   .nsz / .xcz files      the same: compressed with nsz, each NCA is rebuilt and checked against its SHA-256 (a solid .nsz is unpacked into a temporary file
#                          beside the .nup while it imports, about the size of the game; the space this needs is said before the import)
#   a .nup or a dump       the import is skipped; the pack is made from it as it is
#   the pack               scripts/pack_android.py (its own options go after --)
#   --push                 peanuts/scripts/push-pack.py copies the pack and the game to the phone over adb
# Stdlib only. This file's own syntax is Python 3.9's (peanuts/tests/test_peanuts_build.py checks it), but it starts scripts/pack_android.py with the interpreter it
# runs on, and the packer needs its environment (android/environment.yml: Python 3.14). The launchers peanuts-build.command (macOS), peanuts-build.sh (Linux) and
# peanuts-build.bat (Windows) run this with the packer's Python.
#   peanuts_build.py "Game [01006BB00C6F0000].nsp" "Game [01006BB00C6F0000] [Update v1.1.0].nsp" --keys ~/prod.keys   base + update: the .nup beside the first file, then the pack
#   peanuts_build.py "Game folder with .nsp files" --update 131072 --push                                              pick an update, then copy the pack and the .nup to the phone
#   peanuts_build.py "Game [01006BB00C6F0000][v131072].nup" --push --dest "/sdcard/Peanut Roms/Game" -- -j 8         a .nup; the words after -- go to pack_android.py
#   peanuts_build.py "Dump folder" --dry-run --push                                                                    print the commands, write nothing
# Keys: --keys, else NX_KEYS, else ~/.switch/prod.keys: the importer needs your own prod.keys (the import only; packs need none).
# Importer: --importer, else NX_IMPORTER, else built into peanuts/.build/nximport (needs cmake and a C compiler).
# Oodle and Unreal games (dm/games/<title ID>/pc_build.tsv), on Linux and macOS (x86-64 or arm64): the Oodle decoding worker unoodle (dm/third_party/ooz, a GPL-3.0-or-later program
# of its own, built into peanuts/.build/ooz with a C++ compiler and patch) and, for the Unreal ones on Linux, the _nxaes module (peanuts/.build/pymod, a C compiler
# and Python's headers; macOS has CommonCrypto); the pack step then gets DM_OODLE_OOZ and DM_UE_DECODE. Every other game with such a step, and Windows, is refused
# as before (peanuts-docs/development/BUILDER.md).
# --any-version packs an update the game's profile (dm/games/<titleID>/game.tsv) has no build row for. --force-nup rebuilds a .nup that is already there.
# The icon: for .nsp/.xci/.nsz/.xcz inputs the title's icon is written beside the .nup as "<the .nup's name without .nup>.png" (the app and push-pack.py use it; a failure only warns).
# Output: the .nup (beside the first input unless --nup) and the pack (<titleID>-work/android-pack beside the .nup, as pack_android.py writes it).
# --dry-run prints each command instead of importing, packing or pushing; probing and the importer build still run. Errors print [RED] and exit 1.
import argparse, os, platform, re, shlex, shutil, subprocess, sys, sysconfig, time
from collections import namedtuple
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
IMPORT_SRC = REPO / 'dm' / 'peanuts' / 'import'
IMPORT_BUILD = REPO / 'peanuts' / '.build' / 'nximport'
PACK_SCRIPT = REPO / 'scripts' / 'pack_android.py'
PUSH_SCRIPT = REPO / 'peanuts' / 'scripts' / 'push-pack.py'
OOZ_SRC = REPO / 'dm' / 'third_party' / 'ooz'
OOZ_BUILD = REPO / 'peanuts' / '.build' / 'ooz'
NXAES_SRC = REPO / 'dm' / 'peanuts' / 'pack_worker' / 'nxaes.c'
NXYAZ0_SRC = REPO / 'dm' / 'peanuts' / 'pack_worker' / 'nxyaz0.c'
PYMOD_BUILD = REPO / 'peanuts' / '.build' / 'pymod'
WINDOWS = sys.platform == 'win32'
LINUX = sys.platform.startswith('linux')
MAC = sys.platform == 'darwin'
GAME_EXTS = ('.nsp', '.xci', '.nsz', '.xcz')
DEVICE_ROOT = '/sdcard/Peanut Roms'   # the default folder on the phone; push-pack.py's --dest default is the same one (the test compares them)
ENV = dict(os.environ, PYTHONUTF8='1', PYTHONIOENCODING='utf-8', PYTHONUNBUFFERED='1')   # the children print UTF-8, unbuffered, on every OS


def env_dotnet(prefix=None):
    """The folder of the Python environment's own .NET (conda keeps it in <prefix>/lib/dotnet, on Windows in <prefix>/dotnet or <prefix>/Library/dotnet), or None.
    Its activate script sets DOTNET_ROOT and PATH; run with the environment's python alone, the shader translator would not find .NET"""
    prefix = prefix or sys.prefix
    exe = 'dotnet.exe' if WINDOWS else 'dotnet'
    for sub in (('lib', 'dotnet'), ('dotnet',), ('Library', 'dotnet')):
        d = os.path.join(prefix, *sub)
        if os.path.isfile(os.path.join(d, exe)): return d
    return None


def with_dotnet(env, prefix=None):
    """env with the environment's .NET found by the tools started from here: unless DOTNET_ROOT is set (it wins), DOTNET_ROOT and PATH point at it
    and DOTNET_MULTILEVEL_LOOKUP=0 (as conda's activate script does)"""
    d = None if env.get('DOTNET_ROOT') else env_dotnet(prefix)
    if d is None: return env
    return dict(env, DOTNET_ROOT=d, DOTNET_MULTILEVEL_LOOKUP='0', PATH=d + os.pathsep + env.get('PATH', ''))


ENV = with_dotnet(ENV)

PROBE_FILE = re.compile(r'^(?P<path>.+)  \((?P<n>\d+) titles?, [0-9.]+s\)$')
PROBE_SIZE = re.compile(r'^\s+size (?P<title>[0-9A-Fa-f]{16})\s+(?P<size>\d+)\s+unpack (?P<unpack>\d+)\s+check (?P<check>\d+)\s*$')
PROBE_TITLE = re.compile(r'^\s+title (?P<title>[0-9A-Fa-f]{16})\s+app (?P<app>[0-9A-Fa-f]{16})\s+kind (?P<kind>\S+)\s+version (?P<version>\d+)\s+name "(?P<name>.*)"\s+publisher ".*"\s*$')
PACK_DONE = re.compile(r'^done: (?:the modules in )?(?P<path>.*?) \((?:[0-9.]+ MiB|--code-only)')
NAME_BAD = re.compile(r'[<>:"/\\|?*]')
TITLE_IN_NAME = re.compile(r'\[([0-9A-Fa-f]{16})\]')
NAME_TAGS = re.compile(r'\s*\[[^\]]*\]')

Title = namedtuple('Title', 'file title app kind version name')
SIZES = {}   # (file, title ID) -> (its content's bytes, those of solid NCZs to unpack, those of block NCZs to check, its application ID), from the probe
Plan = namedtuple('Plan', 'app name base_file version update_file dlc_files')


def die(msg):
    sys.exit(f'[RED] {msg}')


def say(msg):
    print(msg, flush=True)


def shown(cmd):
    return subprocess.list2cmdline(cmd) if WINDOWS else shlex.join(cmd)


def run(cmd, dry, what, capture=False):
    """Runs cmd on this console (or captures its stdout). Prints the command first; a dry run stops there. Returns (exit code, captured text)."""
    print(('[dry run] ' if dry else '') + '+ ' + shown(cmd), flush=True)
    if dry: return 0, ''
    try:
        if capture:
            r = subprocess.run(cmd, stdout=subprocess.PIPE, env=ENV)
            return r.returncode, r.stdout.decode('utf-8', 'replace')
        return subprocess.call(cmd, env=ENV), ''
    except OSError as e:
        die(f'{what}: cannot run {cmd[0]}: {e}')


def parse_version(s):
    s = str(s).strip()
    if s[:1].lower() == 'v': s = s[1:]
    if not s.isdigit(): die(f'not a version: {s!r} (a number such as 131072 or v131072)')
    return int(s)


def is_dump(d):
    return (d / 'base' / 'exefs').is_dir() or (d / 'exefs').is_dir()


def visible(p):
    return not p.name.startswith('._')   # macOS's AppleDouble files on an exFAT / FAT drive


def classify(inputs):
    """-> (mode, the .nup or dump folder, the .nsp/.xci/.nsz/.xcz files). mode: 'nup', 'dump' or 'nsp'"""
    paths = [Path(x).expanduser() for x in inputs]
    for p in paths:
        if not p.exists(): die(f'{p} does not exist')
    if len(paths) == 1:
        p = paths[0]
        if p.is_file() and p.suffix.lower() == '.nup': return 'nup', p, []
        if p.is_dir() and is_dump(p): return 'dump', p, []
    files = []
    for p in paths:
        if p.is_dir():
            if is_dump(p): die(f'{p} is a dump folder: give it alone (a dump is packed as it is)')
            found = sorted(f for f in p.iterdir() if f.is_file() and visible(f) and f.suffix.lower() in GAME_EXTS)
            if not found: die(f'{p} has no .nsp, .xci, .nsz or .xcz files (top level only), and is no dump folder (base/exefs)')
            files += found
        elif p.suffix.lower() == '.nup':
            die(f'{p}: a .nup is given alone')
        elif visible(p) and p.suffix.lower() in GAME_EXTS:
            files.append(p)
        else:
            die(f'{p} is not a .nsp, .xci, .nsz, .xcz, .nup, a folder of them, or a dump folder')
    unique = []
    for f in files:
        if f not in unique: unique.append(f)
    return 'nsp', None, unique


def importer_sources_newer(exe):
    srcs = sorted(IMPORT_SRC.glob('*.c')) + sorted(IMPORT_SRC.glob('*.h')) + [IMPORT_SRC / 'CMakeLists.txt']
    t = exe.stat().st_mtime
    return any(s.is_file() and s.stat().st_mtime > t for s in srcs)


def build_importer():
    cmake = shutil.which('cmake')
    if not cmake:
        die('the importer needs cmake and a C compiler: cmake (brew install cmake on macOS, your package manager on Linux, cmake.org on Windows), '
            'a C compiler (clang or gcc; on Windows MinGW-w64 GCC from MSYS2 UCRT64 or WinLibs), on PATH; or pass --importer / NX_IMPORTER')
    conf = [cmake, '-S', str(IMPORT_SRC), '-B', str(IMPORT_BUILD), '-DCMAKE_BUILD_TYPE=Release']
    if WINDOWS and not os.environ.get('CMAKE_GENERATOR'): conf += ['-G', 'MinGW Makefiles']
    build = [cmake, '--build', str(IMPORT_BUILD), '--target', 'nximport_cli', '--config', 'Release']
    say(f'building the importer into {IMPORT_BUILD}')
    for cmd in (conf, build):
        rc, _ = run(cmd, False, 'the importer build')
        if rc: die(f'the importer build failed (exit code {rc}): {shown(cmd)}')


def find_importer(args):
    given = args.importer or os.environ.get('NX_IMPORTER')
    if given:
        p = Path(given).expanduser()
        if not p.is_file(): die(f'the importer {p} is not a file (--importer / NX_IMPORTER)')
        return p
    exe = IMPORT_BUILD / ('nximport_cli.exe' if WINDOWS else 'nximport_cli')
    if not exe.is_file() or importer_sources_newer(exe): build_importer()
    if not exe.is_file(): die(f'the importer build left no {exe}')
    return exe


def find_keys(args):
    raw = args.keys or os.environ.get('NX_KEYS') or os.path.join('~', '.switch', 'prod.keys')
    p = Path(raw).expanduser()
    if not p.is_file(): die(f'no keys file at {p}: pass --keys, or set NX_KEYS to your own prod.keys (the importer needs it)')
    return p


def probe(importer, keys, files):
    say(f'probing {len(files)} file(s)')
    rc, out = run([str(importer), '--keys', str(keys), 'probe', *map(str, files)], False, 'probe', capture=True)
    if rc: die(f'probe failed (exit code {rc})')
    titles, with_titles, cur, sized = [], set(), None, {}
    for line in out.splitlines():
        m = PROBE_FILE.match(line)
        if m:
            cur = m.group('path')
            continue
        m = PROBE_SIZE.match(line)
        if m and cur is not None:
            sized[(Path(cur), m.group('title').upper())] = (int(m.group('size')), int(m.group('unpack')), int(m.group('check')))
            continue
        m = PROBE_TITLE.match(line)
        if m and cur is not None:
            titles.append(Title(Path(cur), m.group('title').upper(), m.group('app').upper(), m.group('kind'), int(m.group('version')), m.group('name')))
            with_titles.add(cur)
    for f in files:
        if str(f) not in with_titles: die(f'the importer found no title in {f} (its message is above)')
    for t in titles:
        if (t.file, t.title) in sized: SIZES[(t.file, t.title)] = sized[(t.file, t.title)] + (t.app,)
    return titles


def choose(titles, args):
    bases = [t for t in titles if t.kind == 'base']
    if not bases: die('no base game among the inputs: an update or DLC needs its base game\'s file with it')
    names = {}
    for t in bases: names.setdefault(t.app, t.name)
    apps = sorted(names)
    if len(apps) > 1:
        die('several games among the inputs (give one game\'s files): ' + '; '.join(f'{a} "{names[a]}"' for a in apps))
    app, name = apps[0], names[apps[0]]
    base_file = next(t.file for t in sorted(bases, key=lambda t: t.file.suffix.lower() in ('.nsz', '.xcz')))   # an uncompressed copy first: nothing to unpack
    ups = {}
    for t in titles:
        if t.kind == 'update' and t.app == app: ups.setdefault(t.version, t.file)
    if args.update is not None:
        v = parse_version(args.update)
        if v not in ups: die(f'no update v{v} among the inputs (have: {", ".join("v%d" % x for x in sorted(ups)) or "none"})')
        chosen = v
    else:
        chosen = max(ups) if ups else None
    update_file = ups.get(chosen) if chosen is not None else None
    dlc = []
    for t in titles:
        if t.kind not in ('base', 'update') and t.app == app and t.file not in (base_file, update_file) and t.file not in dlc:
            dlc.append(t.file)
    for t in titles:
        if t.kind == 'update' and t.app == app:
            say(f'  update v{t.version}: {t.file}' + ('  (chosen)' if t.version == chosen else ''))
    say(f'  base {app} "{name}": {base_file}')
    for f in dlc: say(f'  dlc: {f}')
    return Plan(app, name, base_file, chosen, update_file, dlc)


STEP_MARKERS = (
    ('/glslc_capture/', 'GLSLC capture', 'DM_GLSLC_CAPTURE', 'glslc_capture', '*.glslc', 'the game compiles its shaders with GLSLC at run time, and the pack needs the outputs'),
    ('/ue_shaders/', 'Unreal shader archive decoding', 'DM_UE_SHADERS', 'ue_shaders', '*.ushaderbytecode', 'the game keeps its shaders in Unreal archives, which the phone decodes with the game\'s own code'),
)


# What this computer does for a game's Oodle or Unreal shaders is the game's own fact: dm/games/<title ID>/pc_build.tsv, row "decode" (no game is listed by
# title ID here, peanuts-docs/project/ARCHITECTURE.md). oodle: it has Oodle streams, which the unoodle worker decodes, each game checked on a PC against its profile's
# shader keys (dm/third_party/ooz/README.md "Checked"); unreal: an Unreal game whose archives need no Oodle decoder; refuse: no checked decoder (the reason
# follows), refused before the import (check_device_steps) unless a decoder is given (DM_OODLE_OOZ, or the game's own with DM_OODLE_HOST and DM_OODLE_MODULES).
def pc_build(app):
    """-> (decode, note) from dm/games/<app>/pc_build.tsv, or (None, '')"""
    tsv = REPO / 'dm' / 'games' / app / 'pc_build.tsv'
    if tsv.is_file():
        for line in tsv.read_text(encoding='utf-8', errors='replace').splitlines():
            row = line.split('\t')
            if row[0] != 'decode': continue
            if len(row) < 2 or row[1] not in ('oodle', 'unreal', 'refuse') or (row[1] == 'refuse' and (len(row) < 3 or not row[2].strip())):
                die(f'{tsv}: the decode row must be "decode<TAB>oodle|unreal|refuse<TAB>note" (refuse needs its reason): {line!r}')
            return row[1], (row[2] if len(row) > 2 else '')
    return None, ''


def profile_has(app, marker):
    tsv = REPO / 'dm' / 'games' / app / 'shader_map.tsv'
    return tsv.is_file() and marker in tsv.read_text(encoding='utf-8', errors='replace')


def folder_given(var, pat):
    given = os.environ.get(var)
    return bool(given and Path(given).expanduser().is_dir() and any(Path(given).expanduser().glob(pat)))


def stale(out, srcs):
    return not out.is_file() or any(s.is_file() and s.stat().st_mtime > out.stat().st_mtime for s in srcs)


def build_unoodle():
    """-> (peanuts/.build/ooz/unoodle, '') built by dm/third_party/ooz/build.sh when it is missing or older than its sources, or (None, why this computer has none)"""
    if not (LINUX or MAC) or platform.machine().lower() not in ('x86_64', 'amd64', 'arm64', 'aarch64'):
        return None, ('the Oodle worker (dm/third_party/ooz) is built on Linux and macOS, x86-64 and arm64 (its decoder uses x86 SSE2 intrinsics; ooz_neon.h has them '
                      f'for arm64), and this is {platform.machine() or "an unknown processor"} on {sys.platform}')
    exe = OOZ_BUILD / 'unoodle'
    if not stale(exe, [OOZ_SRC / f for f in ('kraken.cpp', 'stdafx.h', 'unoodle.cpp', 'ooz-port.patch', 'ooz-guards.patch', 'ooz-multiarrays.patch', 'ooz-arm64.patch', 'ooz_neon.h', 'build.sh')]): return exe, ''
    cxx = os.environ.get('CXX') or next((c for c in ('g++', 'clang++', 'c++') if shutil.which(c)), None)
    if not cxx: return None, 'the Oodle worker (dm/third_party/ooz) needs a C++ compiler (g++ or clang++) on PATH'
    if not shutil.which('patch'): return None, 'the Oodle worker (dm/third_party/ooz) needs the patch program on PATH'
    say(f'building the Oodle worker into {OOZ_BUILD}')
    rc, _ = run(['sh', str(OOZ_SRC / 'build.sh'), str(exe), cxx], False, 'the Oodle worker build')
    if rc or not exe.is_file(): return None, f'the Oodle worker build failed (exit code {rc}; its messages are above)'
    return exe, ''


def build_nxaes():
    """-> (peanuts/.build/pymod, '') holding _nxaes for this Python (uepak.py reads an Unreal pak's encrypted index with it off the Mac), built from
    dm/peanuts/pack_worker/nxaes.c when it is missing or older than its source, or (None, why this computer has none)"""
    return build_pymod('_nxaes', NXAES_SRC)


def build_nxyaz0():
    """-> (peanuts/.build/pymod, '') holding _nxyaz0 for this Python (shader_split.py's Yaz0 in C, many times faster than its Python loop, which it falls back to
    without the module), built from dm/peanuts/pack_worker/nxyaz0.c when it is missing or older than its source, or (None, why this computer has none)"""
    return build_pymod('_nxyaz0', NXYAZ0_SRC)


def build_pymod(name, src):
    """A module of dm/peanuts/pack_worker for this Python, in peanuts/.build/pymod: (that folder, '') or (None, why this computer has none)"""
    if not LINUX: return None, f'the {name} module ({src.relative_to(REPO).as_posix()}) is built on Linux only'
    inc, suffix = sysconfig.get_paths().get('include') or '', sysconfig.get_config_var('EXT_SUFFIX') or '.so'
    out = PYMOD_BUILD / (name + suffix)
    if not stale(out, [src]): return PYMOD_BUILD, ''
    cc = os.environ.get('CC') or next((c for c in ('gcc', 'clang', 'cc') if shutil.which(c)), None)
    if not cc: return None, f'the {name} module needs a C compiler (gcc or clang) on PATH'
    if not os.path.isfile(os.path.join(inc, 'Python.h')):
        return None, f'the {name} module needs the headers of {sys.executable} (no Python.h in {inc or "its include folder"}: python3-dev or python3-devel)'
    PYMOD_BUILD.mkdir(parents=True, exist_ok=True)
    say(f'building {name} into {PYMOD_BUILD}')
    tmp = PYMOD_BUILD / (name + '.tmp' + suffix)
    rc, _ = run([cc, '-O2', '-Wall', '-fPIC', '-shared', f'-ffile-prefix-map={src.parent}=dm/peanuts/pack_worker', '-I', inc, '-o', str(tmp), str(src)], False, f'the {name} build')
    if rc or not tmp.is_file():
        tmp.unlink(missing_ok=True)
        return None, f'the {name} build failed (exit code {rc}; its messages are above)'
    os.replace(tmp, out)
    return PYMOD_BUILD, ''


def pc_decode(app, name=None):
    """What this computer does itself for a game whose shaders are Oodle-compressed or in Unreal archives -> the settings its pack step gets ({} = nothing: every
    other game, and whatever check_device_steps then refuses).
      DM_OODLE_OOZ   the unoodle worker, for a game whose pc_build.tsv says decode oodle on Linux or macOS when the worker builds; one already set (your own worker) is used
                     for any game. pack_android.py takes that decoder's output only when the split's shader keys are exactly the profile's.
      DM_UE_DECODE   for a game with /ue_shaders/ rows: the split decodes the Unreal archives itself, as the phone's does ('' here; main() names the folder);
                     with PYTHONPATH naming the folder of _nxaes.
    A decode oodle game without /ue_shaders/ rows (Arceus and Z-A) whose worker cannot be had stops here, before the import, unless the game's own decoder is set (DM_OODLE_HOST)."""
    label = f'{name or app} ({app})'
    given = os.environ.get('DM_OODLE_OOZ')
    if given and not Path(given).expanduser().is_file(): die(f'DM_OODLE_OOZ names {given}, which is not a file')
    decode = pc_build(app)[0]
    if not given and not ((LINUX or MAC) and decode in ('oodle', 'unreal')): return {}
    ue = profile_has(app, '/ue_shaders/')
    env = {}
    if given:
        if str(Path(given).expanduser()) != given: env['DM_OODLE_OOZ'] = given = str(Path(given).expanduser())   # the tools start it as it is written: no ~ for them
        say(f'{label}: Oodle streams go to the worker DM_OODLE_OOZ names ({given}); the pack is made only if every shader key is the profile\'s')
    elif decode == 'oodle':
        if not ue and os.environ.get('DM_OODLE_HOST') and os.environ.get('DM_OODLE_MODULES'): return {}   # the game's own decoder is set: nothing to add
        exe, why = build_unoodle()
        if not exe and ue:
            say(f'[RED] {why}')
            return {}
        if not exe:
            die(f'{label} keeps its shaders in Oodle-compressed files, and this computer has no decoder for them: {why}. '
                'Use Build in the Peanuts app on the device: it decodes them with the game\'s own code.')
        env['DM_OODLE_OOZ'] = str(exe)
        say(f'{label}: its Oodle streams are decoded here by {exe} (the open-source ooz decoder, not the game\'s own; dm/third_party/ooz); '
            'the pack is made only if every shader key is the profile\'s')
    if ue and not folder_given('DM_UE_SHADERS', '*.ushaderbytecode') and MAC:
        env['DM_UE_DECODE'] = ''   # uepak.py reads the pak index's AES through macOS's own CommonCrypto: no _nxaes
    elif ue and not folder_given('DM_UE_SHADERS', '*.ushaderbytecode'):
        pymod, why = build_nxaes()
        if not pymod:
            say(f'[RED] {why}')
            return {}
        env['PYTHONPATH'] = str(pymod) + (os.pathsep + os.environ['PYTHONPATH'] if os.environ.get('PYTHONPATH') else '')
        env['DM_UE_DECODE'] = ''
    return env


def check_device_steps(app, name=None, have=()):
    """Refuse, before any import, a game whose shaders need a step that runs the game or the phone's decoder (GLSLC capture, Unreal Oodle archives), which
    a computer cannot do here: the profile's shader_map.tsv has /glslc_capture/ or /ue_shaders/ rows. Not refused when the folder of those files is
    given (DM_GLSLC_CAPTURE / DM_UE_SHADERS), nor for the Unreal step when this computer does it itself (have: pc_decode's settings with DM_UE_DECODE).
    A game whose pc_build.tsv says decode refuse stops here unless a decoder is given"""
    decode, why = pc_build(app)
    if decode == 'refuse' and not os.environ.get('DM_OODLE_OOZ') and not (os.environ.get('DM_OODLE_HOST') and os.environ.get('DM_OODLE_MODULES')):
        die(f'{name or app} ({app}): build it on the phone; the PC builder can\'t decode its archives yet ({why}). '
            'Use Build in the Peanuts app on the device: it decodes them with the game\'s own code.')
    for marker, step, var, folder, pat, why in STEP_MARKERS:
        if not profile_has(app, marker): continue
        if folder_given(var, pat): continue
        if var == 'DM_UE_SHADERS' and 'DM_UE_DECODE' in have: continue
        die(f'{name or app} ({app}) needs a step this computer cannot run: {step} ({why}). Use Build in the Peanuts app on the device: '
            f'it runs that step there. (To make the pack here anyway, set {var} to a folder that holds the {pat} files.)')


def members(app):
    """The programs N > 0 of an application whose program 0 has no profile and that have one (a collection: Kingdom Hearts HD 1.5+2.5 ReMIX is one
    application, its menu program 0 and the games programs 1 and 3) -> [(N, title ID)], [] for every other game. Each is packed from the application's one
    .nup with pack_android.py --program N, as a phone's Prepare packs a program (NUP.md, Programs)"""
    if not app or (REPO / 'dm' / 'games' / app / 'game.tsv').is_file(): return []
    a = int(app, 16)
    if a & 0xF: return []   # a program's own title ID, not an application's
    return [(n, f'{a + n:016X}') for n in range(1, 0x10) if (REPO / 'dm' / 'games' / f'{a + n:016X}' / 'game.tsv').is_file()]   # the low nibble, as Nup.Pkg.program


def check_profile(app, version, any_version):
    tsv = REPO / 'dm' / 'games' / app / 'game.tsv'
    if not tsv.is_file(): die(f'no profile for {app} in dm/games: the pack cannot be made')
    builds = []
    for line in tsv.read_text(encoding='utf-8', errors='replace').splitlines():
        f = line.split('\t')
        if len(f) >= 3 and f[0] == 'build' and re.fullmatch(r'v\d+', f[1]):
            builds.append((int(f[1][1:]), f[2]))
    want = version or 0
    if any(v == want for v, _ in builds): return
    have = ', '.join(f'v{v} ({disp})' for v, disp in builds) or 'none'
    msg = f'profile {app} has no build for update v{want} (the profile supports: {have})'
    if not any_version: die(msg + '; pass --any-version to pack it anyway')
    say(f'[RED] {msg}: going on with --any-version')


def nup_path(args, plan, first_input):
    given = Path(args.nup).expanduser().resolve() if args.nup else None
    if given and not given.is_dir(): return given
    # 'Zelda: Link's Awakening' → 'Zelda - Link's Awakening', as dumps name it; any other character Windows refuses in a name → '-'
    clean = NAME_BAD.sub('-', plan.name.replace(': ', ' - ')).strip().rstrip('.').strip() or plan.app
    return ((given or first_input.resolve().parent) / f'{clean} [{plan.app}][v{plan.version or 0}].nup')


def gb(n):
    return f'{n / 1073741824:.1f} GB'


def say_space(nup, plan, inputs):
    """What the import needs beside the .nup: the game's size, and while a solid .nsz is unpacked that much again (a warning when the folder has less)"""
    size = unpack = 0
    for (f, _title), (s, u, _c, app) in SIZES.items():
        if f in inputs and app == plan.app: size += s; unpack += u   # the game's titles in these files: base, update, add-ons
    if not size: return
    try: free = shutil.disk_usage(nup.parent if nup.parent.is_dir() else Path.cwd()).free
    except OSError: free = None
    line = f'the .nup needs about {gb(size)}' + (f', and unpacking the compressed files about {gb(unpack)} more while it imports' if unpack else '')
    say(line + (f' ({gb(free)} free in {nup.parent})' if free is not None else ''))
    if free is not None and free < size + unpack: say(f'[RED] {nup.parent} may be too small: about {gb(size + unpack)} is needed, {gb(free)} is free')


def import_nup(importer, keys, nup, plan, dry, force):
    inputs = [plan.base_file] + ([plan.update_file] if plan.update_file else []) + plan.dlc_files
    if nup.is_file() and not force and nup.stat().st_mtime > max(f.stat().st_mtime for f in inputs):
        say(f'reusing {nup} (newer than its inputs; --force-nup rebuilds it)')
        return
    tmp = Path(str(nup) + '.tmp')
    say_space(nup, plan, inputs)
    cmd = [str(importer), '--keys', str(keys), 'nup', str(tmp), plan.app.lower(), str(plan.base_file)]
    if plan.update_file: cmd.append(str(plan.update_file))
    cmd += [str(f) for f in plan.dlc_files]
    say(f'importing into {nup}')
    ok = False
    try:
        rc, _ = run(cmd, dry, 'nup')
        if rc: die(f'nup failed (exit code {rc})')
        if not dry: os.replace(tmp, nup)
        ok = True
    finally:
        if not ok and not dry: tmp.unlink(missing_ok=True)
    rc, out = run([str(importer), 'verify', str(nup)], dry, 'verify', capture=True)
    if dry: return
    lines = out.strip().splitlines()
    last = lines[-1] if lines else ''
    if rc or 'ok,' not in last:
        nup.unlink(missing_ok=True)   # so the next run rebuilds it rather than reusing a broken file
        die(f'verify failed for {nup} (the .nup was removed): {last or "no output"}')
    say(last)


def icon_path(nup):
    """The title's icon beside the .nup: the .nup's path with .png in place of .nup (the app and push-pack.py look there)"""
    return nup.with_suffix('.png')


def write_icon(importer, keys, nup, plan, dry, force):
    """nximport_cli icon: the base file, else the update file -> <nup minus .nup>.png. A failure is a warning: the game runs without an icon."""
    png = icon_path(nup)
    inputs = [plan.base_file] + ([plan.update_file] if plan.update_file else [])
    if png.is_file() and png.stat().st_size > 0 and not force and png.stat().st_mtime > max(f.stat().st_mtime for f in inputs):
        say(f'reusing {png} (newer than its inputs)')
        return
    tries = [(plan.base_file, plan.app)] + ([(plan.update_file, '-')] if plan.update_file else [])
    tmp = Path(str(png) + '.tmp')
    for src, tid in tries:
        try:
            rc, _ = run([str(importer), '--keys', str(keys), 'icon', str(src), tid, str(tmp)], dry, 'icon')
        except (OSError, SystemExit): rc = 1
        if dry: return
        if rc == 0 and tmp.is_file() and tmp.stat().st_size > 0:
            os.replace(tmp, png)
            say(f'icon: {png}')
            return
    tmp.unlink(missing_ok=True)
    say(f'[RED] no icon for {plan.app} (the game goes on without one)')


def device_folder(stem):
    """The game's own folder on the phone for a .nup: DEVICE_ROOT/<the .nup's name without its [title ID][version] tags>. A name that is empty, '.' or '..'
    without the tags keeps them (push-pack.py refuses a '.' or '..' part in a device path)"""
    name = NAME_TAGS.sub('', stem).strip()
    if name in ('', '.', '..'): name = stem
    return f'{DEVICE_ROOT}/{name}'


def fallback_pack(folder, app, extra):
    """The pack folder pack_android.py writes when it prints no done: line (the same rule as its main())"""
    for i, a in enumerate(extra):
        if a == '--out' and i + 1 < len(extra): return Path(extra[i + 1]).expanduser().resolve()
        if a.startswith('--out='): return Path(a[len('--out='):]).expanduser().resolve()
    if app is None: return None
    return (folder.resolve().parent / f'{app}-work' / 'android-pack').resolve()


def shader_cache(folder, app, extra):
    """The shader cache folder pack_android.py uses: --shader-cache DIR or --shader-cache=DIR, else the default beside the game"""
    for i, a in enumerate(extra):
        if a == '--shader-cache' and i + 1 < len(extra): return Path(extra[i + 1])
        if a.startswith('--shader-cache='): return Path(a[len('--shader-cache='):])
    return folder.resolve().parent / f'{app or folder.stem}-work' / 'android-shaders' / 'lib'


def pack(target, extra, dry):
    cmd = [sys.executable, str(PACK_SCRIPT), str(target), *extra]
    print(('[dry run] ' if dry else '') + '+ ' + shown(cmd), flush=True)
    if dry: return None
    try:
        p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=ENV, text=True, encoding='utf-8', errors='replace')
    except OSError as e:
        die(f'pack: cannot run {sys.executable}: {e}')
    done = None
    for line in p.stdout:
        line = line.rstrip('\r\n')
        print(line, flush=True)
        m = PACK_DONE.match(line)
        if m: done = m.group('path')
    rc = p.wait()
    if rc: die(f'pack_android.py failed (exit code {rc})')
    return done


PAIR_KEY = re.compile('[0-9a-fA-F]{16}')


def pairs_bytes(game_dir):
    """The game's programs for the preparing step, as the app makes them (dev.peanuts.build.ProfilePairs, build.gradle's rule before it): the rows of
    shader_pairs.tsv then pso_pairs.tsv (lines end at \\n, \\r or \\r\\n), a line starting with '#' or without two 16-digit keys skipped, each pair once as
    written, each row the two keys as 16 bytes. The host stamps how far it prepared a driver's cache with their hash, so they are exactly the app's"""
    seen, out = set(), bytearray()
    for t in ('shader_pairs.tsv', 'pso_pairs.tsv'):
        f = Path(game_dir) / t
        if not f.is_file(): continue
        lines = re.split(r'\r\n|\r|\n', f.read_bytes().decode('utf-8'))
        if lines and lines[-1] == '': lines.pop()
        for line in lines:
            if line.startswith('#'): continue
            c = re.split(r'[ \t\n\x0b\f\r]+', line.strip(''.join(map(chr, range(33)))), 2)
            if len(c) >= 2 and PAIR_KEY.fullmatch(c[0]) and PAIR_KEY.fullmatch(c[1]) and c[0] + c[1] not in seen:
                seen.add(c[0] + c[1])
                out += bytes.fromhex(c[0] + c[1])
    return bytes(out)


def pack_title(pack_dir):
    """The title ID in the pack's pack.tsv (its title_id row), or None"""
    try: lines = (Path(pack_dir) / 'pack.tsv').read_text(encoding='utf-8', errors='replace').splitlines()
    except OSError: return None
    for line in lines:
        key, _, val = line.partition('\t')
        if key == 'title_id' and re.fullmatch(r'[0-9A-Fa-f]{16}', val.strip()): return val.strip().upper()
    return None


def keep_pairs(pack_dir, app):
    """<pack>/kit/pairs.bin, as a build on the phone keeps it (Kits.keep): an app that downloads its build kits plays the pack without one"""
    d = Path(pack_dir) / 'kit'
    d.mkdir(exist_ok=True)
    (d / 'pairs.bin').write_bytes(pairs_bytes(REPO / 'dm' / 'games' / app))


BIG_CLUSTER = 256 * 1024   # an allocation unit at least this large makes the shader cache's one file per shader cost far more than its bytes


def cluster_warning(folder):
    """The warning for a shader library cache in <folder> on a drive with large allocation units, else None. The cache keeps one result file per shader
    (vk_android_build.py results/, a few KB each, kept for the next build), and each file takes at least one unit: on an exFAT drive with 1 MiB clusters,
    Mario Kart 8 Deluxe's 59,302 files took 58 GB for under 1 GB of data. Read with statvfs at the nearest folder that exists; None where it cannot be read
    (Windows, a missing drive)"""
    p = Path(folder)
    while not p.exists() and p != p.parent: p = p.parent
    try: unit = os.statvfs(p).f_frsize
    except (AttributeError, OSError): return None
    if unit < BIG_CLUSTER: return None
    return (f'[RED] the shader library cache {folder} is on a drive whose allocation unit is {unit // 1024} KiB (exFAT and FAT drives often have 1 MiB): '
            f'the cache keeps one small file per shader, so it can take tens of GB there for under 1 GB of data (each file takes {unit // 1024} KiB). '
            'Put the .nup on a local disk (--nup), or the cache (-- --shader-cache DIR); the game files themselves can stay where they are')


def main():
    argv = sys.argv[1:]
    extra = []
    if '--' in argv:
        i = argv.index('--')
        extra, argv = argv[i + 1:], argv[:i]
    ap = argparse.ArgumentParser(description='Peanuts Native in one command: .nsp/.xci/.nsz/.xcz -> .nup -> pack -> (--push) the phone. Words after -- go to pack_android.py.')
    ap.add_argument('inputs', nargs='+', help='a .nup; a dump folder (base/exefs); a folder of .nsp/.xci/.nsz/.xcz files; or such files')
    ap.add_argument('--keys', help='prod.keys for the importer (default: NX_KEYS, else ~/.switch/prod.keys)')
    ap.add_argument('--update', help='the update version to use (default the highest); for a dump, passed to pack_android.py as --version')
    ap.add_argument('--nup', help='the .nup to write or reuse; an existing folder: the .nup goes there, named by default (default: beside the first input, "<name> [<titleID>][v<version>].nup")')
    ap.add_argument('--importer', help='nximport_cli to use (default: NX_IMPORTER, else built into peanuts/.build/nximport)')
    ap.add_argument('--force-nup', action='store_true', help='make the .nup again even if it is newer than its inputs')
    ap.add_argument('--any-version', action='store_true', help='pack even when the profile has no build row for the update')
    ap.add_argument('--push', action='store_true', help='copy the pack and the game to the phone with push-pack.py (adb)')
    ap.add_argument('--dest', help='the folder on the phone for the game (default: /sdcard/Peanut Roms/<game name>, or /sdcard/Peanut Roms for a dump)')
    ap.add_argument('--serial', help='the adb serial of the phone (default: the one device adb lists)')
    ap.add_argument('--dry-run', action='store_true', help='print the commands instead of importing, packing or pushing')
    args = ap.parse_args(argv)

    t0 = time.monotonic()
    timings = {}
    mode, single, files = classify(args.inputs)
    app = None
    nup = None
    dump = None
    if mode == 'nsp':
        t = time.monotonic()
        keys = find_keys(args)
        importer = find_importer(args)
        say('probing the inputs')
        titles = probe(importer, keys, files)
        plan = choose(titles, args)
        progs = members(plan.app)
        for _, pid in progs or [(0, plan.app)]:
            pc = pc_decode(pid, plan.name)
            check_device_steps(pid, plan.name, pc)
            check_profile(pid, plan.version, args.any_version)
        app = plan.app
        nup = nup_path(args, plan, files[0])
        import_nup(importer, keys, nup, plan, args.dry_run, args.force_nup)
        write_icon(importer, keys, nup, plan, args.dry_run, args.force_nup)
        timings['import'] = time.monotonic() - t
        target = nup
        pack_extra = list(extra)
    elif mode == 'nup':
        nup = single.resolve()
        target = nup
        m = TITLE_IN_NAME.search(nup.name)
        app = m.group(1).upper() if m else None
        progs = members(app)
        pc = {}
        for _, pid in progs or ([(0, app)] if app else []):
            pc = pc_decode(pid)
            check_device_steps(pid, None, pc)
        pack_extra = list(extra)
        if args.update is not None: say('[RED] --update is ignored for a .nup: it holds the updates it was made with')
    else:
        progs = []
        dump = single.resolve()
        target = dump
        m = TITLE_IN_NAME.search(dump.name)
        app = m.group(1).upper() if m else None
        pc = pc_decode(app) if app else {}
        if app: check_device_steps(app, None, pc)
        pack_extra = list(extra)
        if args.update is not None and '--version' not in pack_extra:
            pack_extra += ['--version', str(parse_version(args.update))]

    if 'DM_UE_DECODE' in pc:   # the folder the split decodes the Unreal archives into, kept beside the shader package and reused while the paks are the same
        ue = target.resolve().parent / f'{app}-work' / 'android-shaders' / 'ue_shaders'
        pc['DM_UE_DECODE'] = str(ue)
        if not args.dry_run: ue.parent.mkdir(parents=True, exist_ok=True)
    pymod, why = build_nxyaz0()   # shader_split.py's Yaz0 in C, in the folder an Unreal game's _nxaes is in too
    if pymod and 'PYTHONPATH' not in pc: pc['PYTHONPATH'] = str(pymod) + (os.pathsep + os.environ['PYTHONPATH'] if os.environ.get('PYTHONPATH') else '')
    elif not pymod and LINUX: say(f'note: {why}; the split decodes Yaz0 in Python, which is many times slower')
    for k, v in pc.items():
        ENV[k] = v
        say(f'  {k}={v}')
    if progs: say(f'{app} is a collection: its program 0 has no profile, so each game in it with one is packed from the one .nup ('
                  + ', '.join(f'program {n}: {pid}' for n, pid in progs) + ')')
    packs = []   # (title ID, pack folder): the game's, or each program's of a collection
    t = time.monotonic()
    for n, pid in progs or [(0, app)]:
        extra_n = pack_extra + (['--program', str(n)] if n else [])
        cache = shader_cache(target, pid, extra_n)
        if warn := cluster_warning(cache): say(warn)
        done = pack(target, extra_n, args.dry_run)
        if args.dry_run:
            pack_dir = fallback_pack(target, pid, extra_n) or Path('<pack folder>')
        else:
            pack_dir = Path(done) if done else fallback_pack(target, pid, extra_n)
            if pack_dir is None or not pack_dir.is_dir(): die(f'the pack folder was not found (pack_android.py printed no done: line; expected {pack_dir})')
            pid = pid or pack_title(pack_dir)   # a .nup or dump whose name has no [title ID]: the pack says which game it is
            if pid: keep_pairs(pack_dir, pid)
            else: say(f'[RED] {pack_dir}: no title ID in the name nor in pack.tsv, so no kit/pairs.bin (an app that downloads its build kits needs it)')
        packs.append((pid, pack_dir))
    timings['pack'] = time.monotonic() - t
    app = app or packs[0][0]

    device = None
    if args.push:
        # the game's own folder on the phone, named without the .nup name's [title ID][version] tags
        dest = args.dest or (DEVICE_ROOT if dump is not None else device_folder(target.stem))
        t = time.monotonic()
        for i, (_, pack_dir) in enumerate(packs):   # the game once, with the first pack; a collection's other packs beside it
            cmd = [sys.executable, str(PUSH_SCRIPT), str(pack_dir), *(['--game', str(target)] if i == 0 else []), '--dest', dest]
            if args.serial: cmd += ['--serial', args.serial]
            rc, _ = run(cmd, args.dry_run, 'push')
            if rc: die(f'push-pack.py failed (exit code {rc})')
        timings['push'] = time.monotonic() - t
        device = dest

    total = time.monotonic() - t0
    print()
    print(f'game:   {nup if nup else dump}' + ('  (dry run: nothing was written)' if args.dry_run else ''))
    for pid, pack_dir in packs: print(f'pack:   {pack_dir}' + (f'  ({pid})' if len(packs) > 1 else ''))
    if device: print(f'device: {device}')
    print('time:   ' + ', '.join(f'{k} {v:.1f}s' for k, v in timings.items()) + f'; total {total:.1f}s')


if __name__ == '__main__':
    try: main()
    except KeyboardInterrupt: sys.exit('[RED] stopped')
