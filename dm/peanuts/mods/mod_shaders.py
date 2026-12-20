#!/usr/bin/env python3
# PEANUTS: the shaders a files mod brings (peanuts-docs/development/android/SHADERS.md "Shaders a mod brings"). A mod laid over the game's RomFS (DM_ROMFS_OVERLAY) with models of its own
# brings shaders the game's library does not have, and the host skipped their draws ("is not in the shader library"). This tool finds them in the mod's files with
# shader_split.py's own scan (no main, no game files), leaves out every key the game's library has, and translates the rest with vk_android_build.py in this
# process, from a copy of the game's profile whose shader tables are the mod's: a library of the mod's own, which the host searches after the game's
# (DM_VK_SHLIB_MODS, vka_shader.c). The app runs it once per mod and library version (dev.peanuts.mods.ModShaders, PackService MSG_MOD_SHADERS).
#
# Usage: mod_shaders.py <mod RomFS folder> <the game's library (dmsh_vk.lib), or - for none> <output folder>
#   DM_GAME: the game's profile; the shaders step's environment for the rest (J, DM_SPLIT_WORKER, XLATE, SPIRV_VAL, DMSH_VK_*). PN_MOD_SHADERS_WORK: the folder for
#   the scan's package and the translation's results (default: a new one under TMPDIR), removed at the end. Writes <output>/v-<DMSH_VK_CHAIN>/dmsh_vk.lib, or
#   <output>/v-<DMSH_VK_CHAIN>/none when the mod's files hold no shader the game's library lacks; exit 0 then, the build's code when it failed.
import os
import re
import shutil
import sys
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
TOOLS = REPO / 'dm/gfx/tools'
TABLES = ('shader_map.tsv', 'shader_facts.tsv', 'shader_pairs.tsv', 'pso_pairs.tsv')
# the profile copy takes the mod's tables; the game's delta manifest and selected set name the game's keys, which this build does not make
NOT_COPIED = set(TABLES) | {'vk_delta.tsv', 'shader_seen.tsv'}
NONE, LIB = 'none', 'dmsh_vk.lib'


def say(line): print(line, flush=True)


def chain_version():
    """DMSH_VK_CHAIN as the tree's header has it (vk_android_build.py stops when it is not the tools' own): the output's v-<V> folder"""
    m = re.search(r'#define DMSH_VK_CHAIN "([0-9a-f]+)"', (REPO / 'dm/gfx/nvn/dmsh_chain_vk.h').read_text(encoding='utf-8'))
    if not m: raise SystemExit('[RED] dm/gfx/nvn/dmsh_chain_vk.h has no DMSH_VK_CHAIN')
    return m[1]


def map_keys(path):
    """{key: stage} of a shader_map.tsv"""
    out = {}
    with open(path, encoding='utf-8') as f:
        for ln in f:
            c = ln.rstrip('\n').split('\t')
            if len(c) > 4 and c[0].endswith('.bin'): out.setdefault(c[3], c[2])
    return out


def pairs_of(split_dir):
    """The (vertex, pixel) pairs of the scan's pair tables"""
    out = set()
    for n in ('shader_pairs.tsv', 'pso_pairs.tsv'):
        p = os.path.join(split_dir, n)
        if os.path.isfile(p):
            with open(p, encoding='utf-8') as f: out |= {tuple(ln.split()[:2]) for ln in f if ln.strip() and not ln.startswith('#')}
    return out


def scan(romfs, split_dir):
    """shader_split.py's scan of every file of the mod's RomFS (as a full split scans the game's), its package and tables into split_dir. → the files' count"""
    os.environ['DM_SPLIT_SELECTED'] = '0'   # every shader's code: which ones are new is known only after the scan
    os.environ['PN_REUSE'] = '0'            # no kept scan results: those are the game's files' (split_reuse.py)
    sys.path[:0] = [str(TOOLS), str(REPO / 'dm/tools')]
    import shader_split as S
    files = sorted(((os.path.join(dp, f), S.posix_rel(os.path.join(dp, f), romfs)) for dp, _, fs in os.walk(romfs) for f in fs), key=lambda t: t[1])
    say(f'mod shaders: looking for shaders in the mod\'s {len(files):,} files')
    big, todo = S.scan_jobs(files)
    t = S.split_tables([], big, todo, [], int(os.environ.get('J', '1')), None, S.zs_dicts(romfs), None)
    S.write_outputs(t, os.path.join(split_dir, 'pkg'), *(os.path.join(split_dir, n) for n in TABLES))
    return len(files)


def library_keys(path):
    """The keys of a dmsh_vk.lib (none for '-' or a missing file: then every shader of the mod is translated)"""
    if path == '-' or not os.path.isfile(path): return set()
    sys.path.insert(0, str(TOOLS))
    import vk_android_delta as delta
    L = delta.Library(path)
    try: return set(L.index)
    finally: L.close()


def profile_copy(game_dir, split_dir, dest):
    """The game's profile with the scan's tables in place of its own: the translator's answers and switches are the game's, the shaders the mod's"""
    dest.mkdir(parents=True)
    for f in Path(game_dir).iterdir():
        if f.is_file() and f.name not in NOT_COPIED: shutil.copyfile(f, dest / f.name)
    for n in TABLES:
        if os.path.isfile(os.path.join(split_dir, n)): shutil.copyfile(os.path.join(split_dir, n), dest / n)
    return dest


def run_build(argv, env):
    sys.path.insert(0, str(REPO / 'dm/peanuts/reuse'))
    import shader_reuse   # its run_build: vk_android_build.py in this process, the environment put back after it
    return shader_reuse.run_build(argv, env)


def modules_io(lib, keys, sc):
    """{key: the base module's Location-decorated variables of storage class sc} for the keys of lib that it has"""
    import vk_android_delta as delta, vk_android_spv as spv
    try: from compression import zstd
    except ImportError:
        try: from backports import zstd   # pyright: ignore[reportMissingImports]
        except ImportError: zstd = None   # (raw modules need none)
    L = delta.Library(lib); out = {}
    try:
        for k in keys:
            if k not in L.index: continue
            mods = L.entry(L.index[k])[4]
            base = next((m for m in mods if m[0] == 0), None)
            if base: out[k] = set(spv.Module(delta.spirv(base[2], base[3], zstd)).io(sc))
    finally: L.close()
    return out


def unpadded(game_lib, mod_lib, pairs, new):
    """Pairs of a vertex shader the game's library has with a pixel shader translated here whose inputs that vertex module does not write. The host takes the
    game's module for such a vertex shader (it is padded for the game's own pairs): right as long as the mod's pixel shader reads only what it writes, which holds
    for a pair compiled together. → [(vs, ps, missing locations)]"""
    sys.path.insert(0, str(TOOLS))
    import vk_android_spv as spv
    mine = [(v, p) for v, p in pairs if p in new and v not in new]
    if not mine or game_lib == '-' or not os.path.isfile(game_lib): return []
    outs = modules_io(game_lib, {v for v, _ in mine}, spv.SC_OUTPUT)
    ins = modules_io(mod_lib, {p for _, p in mine}, spv.SC_INPUT)
    return [(v, p, sorted(ins[p] - outs[v])) for v, p in sorted(mine) if v in outs and p in ins and ins[p] - outs[v]]


def main(argv):
    if len(argv) != 3: raise SystemExit('usage: mod_shaders.py <mod RomFS folder> <game library or -> <output folder>')
    romfs, game_lib, out = argv
    if not os.path.isdir(romfs): raise SystemExit(f'[RED] {romfs}: no such folder')
    sys.path.insert(0, str(REPO / 'dm/games'))
    import game
    g = game.load()
    lib_dir = Path(out) / ('v-' + chain_version())
    lib_dir.mkdir(parents=True, exist_ok=True)
    for n in (NONE, LIB):
        if (lib_dir / n).exists(): (lib_dir / n).unlink()   # an earlier run's answer goes first: a failed run leaves neither
    work = Path(os.environ.get('PN_MOD_SHADERS_WORK') or tempfile.mkdtemp(prefix='mod_shaders_', dir=os.environ.get('TMPDIR')))
    shutil.rmtree(work, ignore_errors=True); work.mkdir(parents=True)
    try:
        split_dir = work / 'split'
        nfiles = scan(romfs, str(split_dir))
        found = map_keys(split_dir / 'shader_map.tsv')
        base = library_keys(game_lib)
        new = {k for k in found if k not in base}
        say(f'mod shaders: {len(found):,} shaders in the mod\'s {nfiles:,} files, {len(found) - len(new):,} of them in the game\'s library, {len(new):,} to translate')
        if not new:
            (lib_dir / NONE).write_text('the mod\'s files hold no shader the game\'s library lacks\n', encoding='utf-8')
            return 0
        prof = profile_copy(g.dir, split_dir, work / 'profile' / g.id)
        # the results in the work folder (the environment's are the game's own build's), no older library to keep entries from (no manifest names the mod's keys)
        code = run_build(['--target', 'vulkan', str(split_dir / 'pkg'), str(out)] + sorted(new),
                         {'DM_GAME': str(prof), 'DMSH_VK_RESULTS': str(work / 'results'), 'DMSH_VK_DELTA_FROM': '', 'DMSH_VK_ABSENT_FILE': ''})
        if code != 0: return code
        if not (lib_dir / LIB).is_file(): raise SystemExit(f'[RED] mod shaders: the build wrote no {lib_dir / LIB}')
        for v, p, miss in unpadded(game_lib, str(lib_dir / LIB), pairs_of(split_dir), new)[:20]:
            say(f'[RED] mod shaders: pixel shader {p} reads locations {miss} that the game\'s vertex shader {v} does not write: they are undefined in its draws')
        return 0
    finally:
        shutil.rmtree(work, ignore_errors=True)


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
