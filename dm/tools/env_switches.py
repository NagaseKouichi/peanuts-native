#!/usr/bin/env python3
"""The DM_* (and DMSH_VK_*) environment switches the code reads, as one table: peanuts-docs/reference/env_switches.tsv (name, class, meaning; class and meaning kept by hand, peanuts-docs/development/development.md says what
the classes are). A default gate's row has three more columns, epoch, old_default and retire_by (peanuts-docs/development/development.md "Default gates"): a game whose baseline (game.tsv) is
below the epoch keeps the old default. The default gates also go into dm/gfx/vk_android/vka_dgates.h, which the replay reads (vka_dgate.h).
  env_switches.py           write the table and vka_dgates.h: a new switch gets a row with a guessed class and no meaning, a switch nothing reads any more loses its row
  env_switches.py --check   exit 1 when the table or vka_dgates.h is not current, or a row has no meaning, an unknown class or a default gate that cannot hold
  env_switches.py --epoch   print the newest epoch (0 without default gates): a new game's baseline
Writing and --check also print the gate lag: how many games' baselines are below the newest epoch (information only, target 0; it fails nothing).
Either prints the names the docs quote that nothing reads (a removed switch a doc may still describe as working).
Switches read by vendored third-party code (dm/third_party is not scanned) are listed in dm/tools/env_switches_vendored.tsv (name, module directory under dm/third_party). Such a
switch counts as read by the module. When the module's directory is present its sources are scanned too, and a listed switch the module does not read loses its row like any other;
while the module is not vendored yet the list is trusted."""
from pathlib import Path
import ast
import datetime
import re
import subprocess
import sys

REPO = Path(__file__).resolve().parents[2]
TABLE = REPO / 'peanuts-docs/reference/env_switches.tsv'
VENDORED = REPO / 'dm/tools/env_switches_vendored.tsv'   # name<TAB>module: switches read by dm/third_party/<module>
HEAD = 'name\tclass\tmeaning\tepoch\told_default\tretire_by\n'   # a row that is no default gate ends after its meaning
GATES_H = REPO / 'dm/gfx/vk_android/vka_dgates.h'
RETIRED = 'peanuts-docs/reference/env_gates_retired.tsv'   # name and epoch of each default gate whose old path is gone: the newest epoch never falls, and the newest of these is the floor
LEDGER = 'dm/tools/docs_patches.py'   # its OPTION_LEDGER names profile option rows (ledger_options)
AUTO_H = REPO / 'dm/gfx/vk_android/vka_auto.h'   # the switches whose default depends on the driver
CLASSES = ('player', 'path', 'switch', 'diagnostic', 'test')
CODE = ('.c', '.m', '.h', '.inc', '.swift', '.py', '.sh', '.S', '.cpp')   # PEANUTS: .cpp, the companion runtime's sources (dm/peanuts/rt: DM_RT_VALUES)
NAME = r'(?:DM|DMSH_VK)_[A-Z0-9_]*[A-Z0-9]'   # the host's and tools' DM_* switches, and the Android shader build's DMSH_VK_* (vk_android_build.py)
READ = r'(?:getenv\(|environ(?:\.get\(|\[))\s*["\'](' + NAME + r')["\']'   # a literal name in getenv(…), os.environ.get(…) or os.environ[…]


def tracked():
    # android/app/src/main/cpp: the launcher's JNI shim (nxlaunch.c), which reads the game process's own switches (DM_TEST_CRASH)
    out = subprocess.run(['git', 'ls-files', 'dm', 'scripts', 'peanuts-docs', 'README.md', 'android/app/src/main/cpp'], cwd=REPO, capture_output=True, text=True, encoding='utf-8', check=True).stdout.split('\n')
    return [p for p in out if p and 'third_party' not in p.split('/')]


def scan():
    """({switch: files that read it}, {name quoted in the docs: docs})"""
    reads, docs, macros, direct = {}, {}, set(), set()
    for p in tracked():
        path = REPO / p
        if not path.is_file(): continue
        text = path.read_text(encoding='utf-8', errors='replace')
        if p.endswith('.md'):
            for n in set(re.findall(r'`(' + NAME + r')', text)): docs.setdefault(n, set()).add(p)
            continue
        if p.endswith('CMakeLists.txt'):   # PEANUTS: a build's compile definitions (DM_NSP_DIRECT) are macros, not switches
            for l in re.findall(r'(?i)^.*compile_definitions.*$', text, re.M): macros |= set(re.findall(NAME, l))
            continue
        if not p.endswith(CODE) and not p.startswith('scripts/'): continue
        # names the code defines as preprocessor macros (the generated profile header's DM_GAME_*, host constants) are not switches, unless something also reads
        # them from the environment (DM_GAME_ENV, which overrides the profile's macro of that name)
        macros |= set(re.findall(r'#\s*define\s+(' + NAME + r')', text))
        if '/tests/' in p:   # a test's own switches only; the names in its fixtures are data
            found = re.findall(READ, text)
        elif p.endswith('.sh'): found = re.findall(r'\$\{?(' + NAME + r')\b', text) + re.findall(r'["\'](' + NAME + r')["\']', text)
        else: found = re.findall(r'["\'](' + NAME + r')=?["\']', text)   # any quoted name: helpers such as envdir("DM_TEMP", …) read it for their caller
        # a numbered family, its name made with a printf format ("DM_ROMFS_PROGRAM_%d": one switch per program index), is the one switch <NAME>_<n>
        found += [n + '_<n>' for n in re.findall(r'["\'](' + NAME + r')_%[du]["\']', text)]
        direct |= set(re.findall(READ, text))
        for n in set(found): reads.setdefault(n, set()).add(p)
    for n in macros - direct: reads.pop(n, None); docs.pop(n, None)
    for n in ledger_options():   # a profile option's name in docs_patches.py OPTION_LEDGER is the ledger naming that game.tsv row, not a read: one no other code reads has no row
        if n in reads:
            reads[n].discard(LEDGER)
            if not reads[n]: del reads[n]
        if n not in reads: docs.pop(n, None)
    return reads, docs


def ledger_options():
    """the DM_* names of the profile option rows in dm/tools/docs_patches.py OPTION_LEDGER (each is a game.tsv `option` row: the launcher passes it to that game,
    and the game's own option_patch rows, not the host, may be all that uses it). Read from the source, not imported: game.py imports this module, so an import
    here would put docs_patches.py into shader_split.py's scan digest (peanuts/tests/test_split_digest_closure.py)"""
    p = REPO / LEDGER
    if not p.is_file(): return set()
    out = set()
    for n in ast.parse(p.read_text(encoding='utf-8')).body:
        if isinstance(n, ast.Assign) and any(getattr(t, 'id', '') == 'OPTION_LEDGER' for t in n.targets) and isinstance(n.value, ast.List):
            out |= {e.elts[1].value for e in n.value.elts if isinstance(e, ast.Tuple) and len(e.elts) > 1 and isinstance(e.elts[1], ast.Constant)
                    and isinstance(e.elts[1].value, str) and re.fullmatch(NAME, e.elts[1].value)}
    return out


def vendored():
    """{switch: module} from VENDORED; the module's own sources are checked when its directory exists"""
    out = {}
    if VENDORED.exists():
        for l in VENDORED.read_text(encoding='utf-8').split('\n'):
            f = l.split('\t')
            if len(f) == 2 and f[0].startswith(('DM_', 'DMSH_VK_')): out[f[0]] = f[1]
    return out


def vendored_reads(reads):
    """add the listed switches to reads, as read by their module (checked against its sources when present)"""
    for n, mod in vendored().items():
        d = REPO / 'dm/third_party' / mod
        if d.is_dir():
            found = set()
            for f in d.rglob('*'):
                if f.is_file() and f.suffix in CODE: found |= set(re.findall(READ, f.read_text(encoding='utf-8', errors='replace')))
            if n not in found: continue
        reads.setdefault(n, set()).add('dm/third_party/' + mod)


# PEANUTS begin: the fork's switches with a prefix of their own (NX_DEBUG, NXIMPORT_THREADS, PN_BUILD_ID)
def fork_rows():
    """The table's rows whose name has another prefix than NAME's, as they stand, for the table's end: each is kept while a tracked source still reads its name
    with getenv (a row for a switch nothing reads any more loses its place, like any other)"""
    if not TABLE.exists(): return []
    have = [l for l in TABLE.read_text(encoding='utf-8').split('\n') if len(l.split('\t')) == 3 and re.fullmatch(r'[A-Z][A-Z0-9_]*', l.split('\t')[0]) and not l.startswith(('DM_', 'DMSH_VK_'))]
    if not have: return []
    read = set()
    for p in tracked():
        if p.endswith(CODE) and (REPO / p).is_file(): read |= set(re.findall(r'(?:getenv|env_int)\(\s*"([A-Z][A-Z0-9_]*)"', (REPO / p).read_text(encoding='utf-8', errors='replace')))   # env_int: peanuts_gpufloor.c's getenv wrapper (#457)
    return [l + '\n' for l in have if l.split('\t')[0] in read]
# PEANUTS end


def guess(name, files, player):   # a new row's class, for whoever writes its meaning to correct
    if name in player: return 'player'
    if all('/tests/' in f for f in files): return 'test'
    if re.search(r'_(DIR|PATH|FILE|ROOT)$', name): return 'path'
    return 'diagnostic'


def gate_problems(gates):
    """What keeps each default gate {switch: (epoch, old_default, retire_by)} from holding: its columns, and that the replay's gate lookup (vka_env_slow) is the only
    reader of the switch, so every read of it sees the same default; a switch whose default depends on the driver (vka_auto.h) has no one old default"""
    out = []
    auto = set(re.findall(r'VKA_AUTO_ADD\([^;]*?"(DM_[A-Z0-9_]+)"', AUTO_H.read_text(encoding='utf-8'))) if gates else set()
    texts = {p: (REPO / p).read_text(encoding='utf-8', errors='replace') for p in tracked() if gates and p.endswith(CODE) and (REPO / p).is_file()}
    for n, (epoch, old, retire) in sorted(gates.items()):
        if not re.fullmatch('[1-9][0-9]{0,5}', epoch): out.append(f'{n}: epoch {epoch!r} is not a whole number from 1')
        if not re.fullmatch(r'-?[0-9]+(\.[0-9]+)?', old): out.append(f'{n}: old_default {old!r} is not a number (the replay reads it as one)')
        try:
            datetime.date.fromisoformat(retire if re.fullmatch(r'\d{4}-\d{2}-\d{2}', retire) else '')
        except ValueError:
            out.append(f'{n}: retire_by {retire!r} is not a date (YYYY-MM-DD)')
        if n in auto: out.append(f'{n}: its default depends on the driver (vka_auto.h), so one old default cannot stand for it')
        quoted = {p: len(re.findall(r'["\']' + n + r'=?["\']|\$\{?' + n + r'\b', t)) for p, t in texts.items()}   # as scan() finds reads
        via = {p: len(re.findall(r'VKA_ENVF?\(\s*"' + n + '"', t)) for p, t in texts.items()}
        if not any(via.values()): out.append(f'{n}: nothing reads it through VKA_ENV, the only reader that applies default gates')
        defaults = [d.strip() for t in texts.values() for d in re.findall(r'VKA_ENVF?\(\s*"' + n + r'"\s*,\s*([^()]*?)\)', t)]
        if len(defaults) < sum(via.values()) or len(set(defaults)) > 1 or not all(re.fullmatch(r'-?[0-9]+(\.[0-9]+)?', d) for d in defaults):
            out.append(f'{n}: its VKA_ENV reads do not share one number as their default, so one old default cannot stand for them')
        others = [p for p in texts if quoted[p] > via[p] and '/tests/' not in p and p not in ('dm/gfx/vk_android/vka_ctl.c', 'dm/gfx/vk_android/vka_dgates.h', LEDGER)]   # vka_ctl.c: the live tables name keys; docs_patches.py: the option ledger names them
        if others: out.append(f'{n}: read besides VKA_ENV, where no default gate applies ({", ".join(others)})')
    lines = (REPO / RETIRED).read_text(encoding='utf-8').split('\n') if (REPO / RETIRED).is_file() else []
    if lines[:1] != ['name\tepoch']: out.append(f'{RETIRED}: its first line is not "name<TAB>epoch"')
    for l in lines[1:]:
        f = l.split('\t')
        if l and (len(f) != 2 or not re.fullmatch(NAME, f[0]) or not re.fullmatch('[1-9][0-9]{0,5}', f[1])): out.append(f'{RETIRED}: {l!r} is not a retired default gate (name, epoch)')
        elif l and f[0] in gates: out.append(f'{f[0]}: retired ({RETIRED}) and still a default gate')
    return out


def gates_h(gates):
    """vka_dgates.h for the default gates {switch: (epoch, old_default, retire_by)}, by epoch"""
    rows = sorted(gates.items(), key=lambda g: (int(g[1][0]) if g[1][0].isdigit() else 0, g[0]))
    return ('// Generated by dm/tools/env_switches.py from peanuts-docs/reference/env_switches.tsv (a default gate\'s epoch and old_default); do not edit. vka_dgate.h reads it.\n'
            '// X(switch, epoch, old default): a game whose baseline is below the epoch keeps the old default\n'
            '#define VKA_DGATES(X)' + ''.join(f' \\\n    X("{n}", {e}u, {d})' for n, (e, d, _) in rows) + '\n')


def window(repo=REPO):
    """(F, E): the newest epoch of a retired default gate, and the newest of any, retired ones included, so E never falls; 0 without default gates. A game's baseline lies in
    F to E: above E it needs a newer app, below F the old defaults it keeps are gone"""
    def epochs(path, cols):
        p = Path(repo) / path
        lines = p.read_text(encoding='utf-8').split('\n') if p.is_file() else ['']
        head = lines[0].split('\t')
        if not set(cols) <= set(head): return [0]
        i = [head.index(c) for c in cols]
        return [0] + [int(f[i[0]]) for f in (l.split('\t') for l in lines[1:]) if len(f) > max(i) and re.fullmatch('[1-9][0-9]{0,5}', f[i[0]]) and all(f[k] for k in i)]
    floor = max(epochs(RETIRED, ('epoch',)))
    return floor, max(floor, *epochs('peanuts-docs/reference/env_switches.tsv', ('epoch', 'old_default')))


def gate_lag(epoch, games=REPO / 'dm/games'):
    """(games whose baseline is below epoch, games): each lagging game still runs at least one old default. A profile is a dm/games/<id>/game.tsv; its baseline
    row is read as game.py reads it (0 without the row)"""
    lag, n = [], 0
    for t in sorted(Path(games).glob('*/game.tsv')):
        n += 1
        m = re.search(r'(?m)^baseline\t([0-9]+)$', t.read_text(encoding='utf-8', errors='replace'))
        if (int(m.group(1)) if m else 0) < epoch: lag.append(t.parent.name)
    return lag, n


def rows():
    """(table text, vka_dgates.h text, rows without a meaning or with an unknown class, what keeps a default gate from holding, names the docs quote that nothing reads)"""
    reads, docs = scan()
    vendored_reads(reads)
    player = set()   # (the iOS / Mac launcher's player-switch list is gone) a row keeps its class, a new one is guessed
    kept = {}
    if TABLE.exists():
        for l in TABLE.read_text(encoding='utf-8').split('\n'):
            f = l.split('\t')
            if len(f) in (3, 6) and f[0].startswith(('DM_', 'DMSH_VK_')): kept[f[0]] = f[1:]
    out, bad, gates = [], [], {}
    for n in sorted(reads):
        cls, meaning, *gate = kept.get(n, [guess(n, reads[n], player), ''])
        if cls not in CLASSES or not meaning.strip(): bad.append(n)
        gate = gate if any(gate) else []   # empty gate columns: a plain row
        if gate: gates[n] = tuple(gate)
        out.append('\t'.join([n, cls, meaning, *gate]) + '\n')
    for l in fork_rows():   # PEANUTS: after the DM_* rows, as written
        if l.split('\t')[1] not in CLASSES or not l.split('\t')[2].strip(): bad.append(l.split('\t')[0])   # PEANUTS
        out.append(l)   # PEANUTS
    families = [n[:-len('_<n>')] for n in reads if n.endswith('_<n>')]   # the docs name a family as `<NAME>_<n>` (quoted up to <NAME>) or by a member (`<NAME>_0`)
    unread = sorted(n for n in docs if n not in reads and not n.endswith('_') and not any(n == f or re.fullmatch(re.escape(f) + r'_\d+', n) for f in families))
    return HEAD + ''.join(out), gates_h(gates), bad, gate_problems(gates), unread


if __name__ == '__main__':
    if sys.argv[1:] == ['--epoch']:
        print(window()[1])
        sys.exit(0)
    text, gates_text, bad, gate_bad, unread = rows()
    if unread: print('quoted in the docs but read nowhere (check that each mention says it was removed): ' + ' '.join(unread))
    epoch = window()[1]
    lag, ngames = gate_lag(epoch)
    print(f'gate lag: {len(lag)} of {ngames} games have a baseline below the newest epoch {epoch} (information, target 0)')
    if sys.argv[1:] == ['--check']:
        problems = []
        if not TABLE.exists() or TABLE.read_text(encoding='utf-8') != text: problems.append('peanuts-docs/reference/env_switches.tsv does not list the switches the code reads: run dm/tools/env_switches.py, then write the new rows\' meanings')
        if bad: problems.append('switches without a meaning or a class (one of ' + ', '.join(CLASSES) + '): ' + ' '.join(bad))
        if not GATES_H.exists() or GATES_H.read_text(encoding='utf-8') != gates_text: problems.append('dm/gfx/vk_android/vka_dgates.h is not the table\'s default gates: run dm/tools/env_switches.py')
        problems += ['default gate ' + x for x in gate_bad]
        print('\n'.join(problems))
        sys.exit(1 if problems else 0)
    TABLE.write_text(text, encoding='utf-8', newline='\n')   # LF on Windows too: the file is kept byte for byte (.gitattributes: -text)
    print(f'{TABLE.relative_to(REPO)}: {text.count(chr(10)) - 1} switches, {len(bad)} without a meaning')
    GATES_H.write_text(gates_text, encoding='utf-8', newline='\n')
    for x in gate_bad: print('default gate ' + x)
