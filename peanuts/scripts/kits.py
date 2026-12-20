#!/usr/bin/env python3
"""Build kits and mod kits for developers (peanuts-docs/development/BUILD-KITS.md, "Making and checking kits"): make each game's kit, prove it right, compare two releases and try kits
on a phone. Python 3 and its standard library only; every command exits non-zero on any problem.

  kits.py build [--only <title ID>...] [--add <title ID>...] [--version V]
      ./gradlew nxKits for the release's games (android/app/gradle.properties' nxGames, as the release APK) or these, with the fake pack engine (no stage).
      --add: and these games, which the APK does not list: the signed index adds them (Kits.overlay). Only a data-only profile, without patches.py
      (its patch tables as data, patches.tsv, are in its kit).
  kits.py build --unsigned (--only <title ID>... | --add <title ID>...) [--version V] [--source TEXT]
      for a test of Allow unsigned build kits (BUILD-KITS.md, "Unsigned kits"): nxKits for these games, then each one's kit as an UNSIGNED kit,
      kit-<title ID>-unsigned.zip in android/app/build/nxkits-unsigned: kit.tsv says its version (the notes' newest), its source and the game's index row
      (the app adds the game from it when it does not list the game). No manifest names it, so the app asks the player before it uses it.
  kits.py install --unsigned --serial <serial> [--only <title ID>...]
      the unsigned kits into the phone's Download folder (shared storage, never an app's own files): pick one with Use a kit file… and answer the question.
  kits.py verify [<dir>] [--complete] [--only <title ID>...] [--twice [--version V]] [--allow-dev-seeds]
      each kit, the manifest and the game index in <dir> (default android/app/build/nxkits) against the tree and build.gradle's own rules, and no kit's
      baseline below the newest retired default-gate epoch (peanuts-docs/reference/env_gates_retired.tsv), and from 0.2.0 on each kit's minimum app version (min-app);
      --twice runs nxKits twice first and wants the same bytes both times.
  kits.py equivalence [--only <title ID>...]
      from the tree alone: a remote tools.zip with each game's kit placed over it (Kits.place) holds what a bundled tools.zip holds of the game.
  kits.py diff <old manifest> <new manifest> [--kits <dir>...]
      each game unchanged, delta only (its shader delta manifest alone), play only, build, new or gone; with the kits at hand, the files that changed.
  kits.py install --serial <serial> [--only <title ID>...] [--app <package>] [<dir>]
      the kits, the manifest and the game index into a test app's cache over adb (dev.nxnative.android.test.peanuts, or another test app with --app, never
      the Peanuts Native app), for a test without GitHub.
  kits.py next [--only <title ID>...] [<dir>] [--date YYYY-MM-DD]
      a new version on top of the notes (peanuts/kits/games/<title ID>.tsv) of each release game, or these, that changed since its newest one: a draft with the
      authors and pull requests from the commits, and a changed row when its baseline rose. Put its sentences in better words before you commit it.
  kits.py stamp [<dir>] [--only <title ID>...] [--again]
      the digest of each game's kit into its newest version, so that verify sees a kit that changed without a new version.
  kits.py history [<file>]
      the history the app reads, from the notes; release-kits.sh publishes it and a remote APK carries it.
  kits.py published <new manifest> [<published manifest>...] [--history <published history>]
  kits.py merge <published manifest or index, or -> <new manifest or index> --only <title ID>...
      both for release-kits.sh: that no published version changes, and a fix's manifest and game index.
  kits.py mods build [<dir>] [--only <title ID>...] [--list-only]
      the mod kits (BUILD-KITS.md, "Mod kits"): each port's kit, modkit-<title ID>-<port>-<first 12 hex digits of its SHA-256>.zip, made from
      dm/games/<title ID>/mod_ports/<port>.tsv and its versions and notes in peanuts/kits/mods/, and their list, modkits.tsv, into <dir> (default
      android/app/build/nxmodkits). The APK build runs it (build.gradle nxModKitsAssets); --list-only: the list alone, what a remote APK carries.
  kits.py mods verify [<dir>]
      each mod kit and the list in <dir> are what this tree makes, a kit holds one recipe and no code, the recipe writes nowhere but into romfs/, its version needs
      at least the port level its rows ask for (dev.peanuts.mods.ModPort), and the notes are words for players.
  kits.py mods merge <published list, or -> <new list>
      for release-kits.sh: the published list with this tree's versions. A published version whose recipe changed is refused: a change is a new version.
  kits.py mods install --serial <serial> [<dir>]
      the list and the mod kits into the test app's cache over adb, for a test without GitHub.
  kits.py tag [<version>]
      the kits release of an app version's line (default peanuts/VERSION): kits for 0.1.x, kits-<major>.<minor> from 0.2.0 on (Kits.tag).
  kits.py min-app <version> <dir>
      each kit's minimum app version in <dir> (nxKits' kits of a release of <version>): the highest of its line's X.Y.0 and the first app versions
      (peanuts/kits/first-versions.tsv) of what it holds; nxKits writes it into the manifest from 0.2.0 on, and verify checks it.
  kits.py keygen <private key file>
      a new signing key: the private half to that file, outside the repository (whoever publishes the kits keeps it), the public half to
      peanuts/kits/signing-key.pub, which every remote APK carries.
  kits.py sign <private key file> <file>...
      <file>.sig for each (release-kits.sh: the manifest, the index, the history), checked with peanuts/kits/signing-key.pub. Both need openssl.

Developed by @davdxpx.
"""
import argparse
import datetime
import hashlib
import io
import os
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
DIR = 'android/app/build/nxkits'
GENERATED = 'android/app/build/generated/nxgenericprofile/assets/profiles'   # nxGenericProfiles' play files, what the APK carries
BAKED = 'android/app/build/generated/nxkits/assets/kits/manifest.tsv'   # the manifest a remote APK carries
BAKED_INDEX = 'android/app/build/generated/nxkits/assets/kits/index.tsv'   # and its game index
GAME_NOTES = 'peanuts/kits/games'   # each game's versions and what each changed
NOTES_HEAD = '# kit notes\tformat 1'
HISTORY_HEAD = '# build kit history\tformat 1'
MANIFEST_COLUMNS = '# title ID\tversion\tfile\tsize\tsha256\tbuild\tplay'   # and baseline and min_app from 0.2.0 on (has_baselines)
FIRSTS = 'peanuts/kits/first-versions.tsv'   # what a kit may hold that an app reads only from some version on, and that version (min_app)
FIRSTS_HEAD = '# first app versions\tformat 1'
APP = re.compile(r'\d{1,6}\.\d{1,6}\.\d{1,6}(?:\.\d{1,6})?')   # an app version as a manifest's min_app column names it (X.Y.Z, a hotfix X.Y.Z.W)
SIGNING_KEY = 'peanuts/kits/signing-key.pub'   # the releases' public key a remote APK carries (build.gradle NX_KITS_KEY, Kits.signed)
MAX_KIT = 64 << 20   # Kits.MAX_KIT: the app takes no manifest with a larger kit, so one would stop every game's kits
TEST_APP = 'dev.nxnative.android.test.peanuts'   # never the Peanuts Native release (dev.nxnative.android.peanuts): players' data
RELEASE_APP = 'dev.nxnative.android.peanuts'   # install --app refuses it
INDEX_CODE = 48   # the index column that says the game's profile has code (build.gradle codeOf, Profile.parse, Kits.CODE_COLUMN): "1" with a patches.py
KIT_GAMES = 'dm/games/'   # kit format (kept for 0.2.0/0.2.1 kit compatibility)
TOOLS_GAMES = 'dm/games/'   # folder prefix inside tools.zip and the unpacked tools directory
KIT_TIME = (1980, 2, 1, 0, 0, 0)   # nxKits' fixed entry time, new GregorianCalendar(1980, 1, 1) (months count from 0)
KIT_COMMENT = b'Developed by @davdxpx'   # every kit's zip comment, as nxKits writes it
PLAY = ('profile.bin', 'seed', 'programs')
KINDS = ('about', 'new', 'game', 'fixed', 'changed', 'shaders', 'not')   # KitNotes: where it comes from, new, a game version, fixed, another default, shaders, no longer (or not) in it
KNOWN = 'known'   # a build kit's known issue: a row above its versions for as long as it is true (KitNotes.KNOWN, the game's page in About › Games)
SHADER_TABLES = ('shader_map.tsv', 'shader_pairs.tsv', 'pso_pairs.tsv')
ID = re.compile('[0-9A-F]{16}')
UNSIGNED_DIR = 'android/app/build/nxkits-unsigned'   # kits.py build --unsigned: kits no manifest names, for a test of Allow unsigned build kits
UNSIGNED_SOURCE = 'kits.py build --unsigned, a test kit not checked by the project'
PHONE_DOWNLOAD = '/sdcard/Download'   # where install --unsigned puts them: the system file picker shows it
MOD_DIR = 'android/app/build/nxmodkits'
MOD_NOTES = 'peanuts/kits/mods'
MOD_LIST = 'modkits.tsv'
MOD_HEAD = '# mod kits\tformat 1'
MOD_PORT_JAVA = 'android/app/src/main/java/dev/peanuts/mods/ModPort.java'
MOD_MAX_KIT = 1 << 20   # ModKits.MAX_KIT
MOD_PORT = re.compile('[a-z0-9-]{1,32}')
CATALOG = 'peanuts/catalog'   # the mods the app offers under Get mods (BUILD-KITS.md, "The catalogue"), one file an entry
CATALOG_HEAD = '# catalog entry\tformat 1'
STATES = ('works', 'broken', 'port', 'build', 'untested')   # a status row's state (ModCatalog.Status)
LICENSES = ('download-install', 'ask-ok')   # what the mod's makers allow: download and install by a player, or more, asked and answered
OLD_ROW = re.compile(r'[a-z]{1,16}\t[0-9A-F]{16}\t[a-z0-9-]{1,32}\t[^\t]+(\t.*)?')   # the shape every row needs, or an app of 0.1.10 or later drops the whole list
VERSION = re.compile(r'(0|[1-9]\d{0,2})\.(0|[1-9]\d{0,2})\.(0|[1-9]\d{0,2})')
AUTHORS = r'([A-Za-z0-9][A-Za-z0-9-]{0,38}(,[A-Za-z0-9][A-Za-z0-9-]{0,38})*)?'   # GitHub logins
# Gradle's default excludes (Ant's DirectoryScanner list): a Zip task such as nxPackTools leaves these out, nxKits' own walk of a folder does not
DEFAULT_EXCLUDES = ('**/*~', '**/#*#', '**/.#*', '**/%*%', '**/._*', '**/CVS', '**/CVS/**', '**/.cvsignore', '**/SCCS', '**/SCCS/**', '**/vssver.scc',
                    '**/.svn', '**/.svn/**', '**/.DS_Store', '**/.git', '**/.git/**', '**/.gitattributes', '**/.gitignore', '**/.gitmodules',
                    '**/.hg', '**/.hg/**', '**/.hgignore', '**/.hgsub', '**/.hgsubstate', '**/.hgtags', '**/.bzr', '**/.bzr/**', '**/.bzrignore')


class Problem(Exception):
    pass


def sha(b):
    return hashlib.sha256(b).hexdigest()


def ant(pattern):
    """An Ant (Gradle) path pattern as a regular expression: ** any number of folders, none too; * and ? within one name"""
    rx = re.escape(pattern).replace(r'\*\*/', '(?:.*/)?').replace(r'/\*\*', '(?:/.*)?').replace(r'\*', '[^/]*').replace(r'\?', '[^/]')
    return re.compile(rx + r'\Z')


def block(text, start):
    """The text of a Groovy block from its start to its closing brace"""
    i = text.index(start)
    depth = 0
    for k in range(text.index('{', i), len(text)):
        depth += {'{': 1, '}': -1}.get(text[k], 0)
        if depth == 0:
            return text[i:k + 1]
    raise ValueError(start + ' is not closed')


def rules(repo):
    """build.gradle's two rules for a game's folder, read from build.gradle itself so neither has a copy here to keep in step: what nxPackTools (tools.zip)
    takes (each include pattern, with the mode it holds in and whether it names the APK's games or every profile) and leaves out, with Gradle's
    default excludes, and what nxKits skips. An include or exclude line of nxPackTools this cannot read stops it, so tools_files never models less or more
    than Gradle zips"""
    g = (repo / 'android/app/build.gradle').read_text(encoding='utf-8')
    try:
        tools, kits = block(g, "tasks.register('nxPackTools', Zip)"), block(g, "tasks.register('nxKits')")
    except ValueError as e:
        raise Problem(f'android/app/build.gradle: {e}')
    if re.findall(r'\bfrom\(([^)]*)\)', tools) != ['repo']:
        raise Problem("build.gradle's nxPackTools takes files from more than the repository root (from(repo)): kits.py's tools_files models that one")
    includes, excludes = [], []
    for line in tools.splitlines():
        code = line.split('//')[0].strip()
        if not re.search(r'\b(include|exclude)\b', code):
            continue
        m = re.fullmatch(r"""nxGames\.each \{ include nxKits == 'remote' \? "(dm/games/\$it/[^"]*)" : "(dm/games/\$it/[^"]*)" \}""", code)
        if m:
            includes += [('remote', 'apk', m[1]), ('bundled', 'apk', m[2])]
            continue
        m = re.fullmatch(r"(?:if \(nxKits ([!=])= 'remote'\) )?(include|exclude) ('[^']+'(?:, '[^']+')*)", code)
        if not m:
            raise Problem(f"build.gradle's nxPackTools has an include or exclude line kits.py cannot read: {code}")
        pats = re.findall(r"'([^']+)'", m[3])
        if m[2] == 'exclude':
            if m[1]:
                raise Problem(f"build.gradle's nxPackTools has an exclude that holds in one mode only, which kits.py does not model: {code}")
            excludes += pats
        else:
            modes = ('bundled', 'remote') if not m[1] else ('remote',) if m[1] == '=' else ('bundled',)
            includes += [(mode, 'all', p) for mode in modes for p in pats]
    m = re.search(r"def skip = \{ String rel -> rel\.startsWith\('mod_ports/'\) \|\| rel in \[([^\]]*)\] \|\| rel\.split\('/'\)\.any \{ it in \[([^\]]*)\] \}", kits)
    if not includes or not excludes or not m:
        raise Problem("build.gradle: nxPackTools' includes and excludes or nxKits' skip rule are not where kits.py reads them")
    if "|| rel.endsWith('.py') }" not in kits:
        raise Problem("build.gradle: nxKits no longer leaves code (.py) out of a kit: kit_files models that it does")
    names = lambda s: set(re.findall(r"'([^']+)'", s))
    r = {'include': [(mode, scope, p) for mode, scope, p in includes], 'exclude': [ant(p) for p in excludes + list(DEFAULT_EXCLUDES)],
         'skip_top': names(m[1]), 'skip_part': names(m[2])}
    # a game's patch tables (patches.tsv) are kit data: a remote tools.zip must not carry them, or the launcher's key (PackCheck) and the packer's could read two copies
    if any(ant(p.replace('$it', '*')).match('dm/games/0100000000000000/patches.tsv') for mode, _, p in includes if mode == 'remote'):
        raise Problem("build.gradle's nxPackTools takes dm/games/*/patches.tsv into a remote tools.zip too: only its kit carries a game's patch tables")
    # and code is in no kit: a remote tools.zip must carry every profile's patches.py, as Kits.place keeps it
    if not any(scope == 'all' and ant(p).match('dm/games/0100000000000000/patches.py') for mode, scope, p in includes if mode == 'remote'):
        raise Problem("build.gradle's nxPackTools no longer takes every profile's patches.py into a remote tools.zip: no kit carries code")
    return r


def walk(repo, g):
    d = repo / 'dm/games' / g
    return {f.relative_to(d).as_posix(): f for f in sorted(d.rglob('*')) if f.is_file()}


def tools_files(repo, g, mode, r, files=None, apk=True):
    """What tools.zip takes of dm/games/<g>/ (nxPackTools), by its path in the zip, with build.gradle's own include and exclude patterns (rules): for a game
    the APK lists (apk, nxGames) every file in a bundled APK, its game.tsv in a remote one; for every profile, its patches.py in both and its patches.tsv
    in a bundled one; a mod port in none (it comes as a mod kit, mod_make). A remote one has no patches.tsv and none of the files its rows name (variant_rows,
    variant_pin, step_reloc_block): the patch tables are data, which the game's kit carries (kit_files)"""
    inc = [ant(p.replace('$it', g)) for m, scope, p in r['include'] if m == mode and (apk or scope == 'all')]
    out = {}
    for sub, f in (files if files is not None else walk(repo, g)).items():
        path = f'{TOOLS_GAMES}{g}/{sub}'
        if any(x.match(path) for x in inc) and not any(x.match(path) for x in r['exclude']):
            out[path] = f
    return out


def kit_files(repo, g, r, files=None):
    """What nxKits puts of dm/games/<g>/ into the game's kit (under KIT_GAMES): its data, patches.tsv and the files its rows name too, and no code (patches.py comes with the
    APK's tools.zip)"""
    return {f'{KIT_GAMES}{g}/{sub}': f for sub, f in (files if files is not None else walk(repo, g)).items()
            if sub not in r['skip_top'] and not set(sub.split('/')) & r['skip_part'] and not sub.endswith('.py') and not sub.startswith('mod_ports/')}


# the patches.tsv rows that name a file below the profile folder (dm/games/README.md), by kind: the column of the file and of its SHA-256 (0 is the kind)
TABLE_FILE_ROWS = {'variant_rows': (3, 4), 'variant_pin': (2, 3), 'step_reloc_block': (2, 3)}


def table_files(text):
    """The files a patches.tsv's rows name, {path below the profile folder: SHA-256 the row pins}. The rewriter reads them beside the table; one missing is
    no error there (no variant, no frame step), so a kit must carry each"""
    out = {}
    for line in text.splitlines():
        c = line.split('\t')
        if c[0] in TABLE_FILE_ROWS:
            f, h = TABLE_FILE_ROWS[c[0]]
            if len(c) > h:
                out[c[f]] = c[h]
    return out


def compare(a, b, an, bn):
    """What differs between two {path: SHA-256} trees"""
    return ([f'{p}: only in {an}' for p in sorted(set(a) - set(b))] + [f'{p}: only in {bn}' for p in sorted(set(b) - set(a))]
            + [f'{p}: not the same bytes in {an} and {bn}' for p in sorted(set(a) & set(b)) if a[p] != b[p]])


def release_games(repo):
    """The release APK's games: android/app/gradle.properties' nxGames (peanuts/release-titles.txt; test_android_games.py keeps the two the same)"""
    for line in (repo / 'android/app/gradle.properties').read_text(encoding='utf-8').splitlines():
        if line.startswith('nxGames='):
            return [g.strip() for g in line[len('nxGames='):].split(',') if g.strip()]
    raise Problem('android/app/gradle.properties has no nxGames row')


def has_code(repo, g):
    """Whether the game's profile has code (dm/games/<g>/patches.py): it comes only with an APK, so a kit cannot add the game (D1). Its patch tables as data rows
    (patches.tsv) are no code: they come with the kit"""
    return (Path(repo) / 'dm/games' / g / 'patches.py').is_file()


def added_problems(repo, games):
    """Why these games, which the release APK does not list, cannot be added by a build kit: no profile, or a profile with code. [] when each can"""
    out = []
    for g in games:
        if not (Path(repo) / 'dm/games' / g / 'game.tsv').is_file():
            out.append(f'{g}: no profile (dm/games/{g}/game.tsv)')
        elif has_code(repo, g):
            out.append(f'{g}: its profile has code (patches.py), which only an app release brings: a build kit cannot add the game')
    return out


def prewarm(repo):
    """The release seeds' SHA-256 by title ID (peanuts/prewarm-sha256.tsv)"""
    p = repo / 'peanuts/prewarm-sha256.tsv'
    return dict(line.split('\t')[:2] for line in p.read_text(encoding='utf-8').splitlines() if line.strip()) if p.is_file() else {}


def game_name(repo, g):
    p = repo / 'dm/games' / g / 'game.tsv'
    rows = [line.split('\t') for line in p.read_text(encoding='utf-8').splitlines()] if p.is_file() else []
    return next((c[1] for c in rows if c[0] == 'name' and len(c) > 1), '')


def version_of(repo):
    return (repo / 'peanuts/VERSION').read_text(encoding='utf-8').strip()


# ----- the manifest and the kit

def read_manifest(path):
    """A manifest's head {app, commit, line} and its rows by title ID, as nxKits writes it and Kits.parse reads it; Problem when it is not well formed"""
    path = Path(path)
    text = path.read_text(encoding='utf-8')
    lines = text.split('\n')
    m = re.fullmatch(r'# build kits\tformat 1\tapp (\S+)\tcommit (\S+)', lines[0])
    if not m or not text.endswith('\n'):
        raise Problem(f'{path}: not a format 1 manifest ("# build kits<TAB>format 1<TAB>app V<TAB>commit C", one row a line)')
    rows = {}
    for n, line in enumerate(lines[1:-1], 2):
        if line.startswith('#'):
            continue
        c = line.split('\t')
        if (len(c) not in (7, 8, 9) or not ID.fullmatch(c[0]) or not VERSION.fullmatch(c[1]) or not re.fullmatch(r'kit-[0-9A-F]{16}-[0-9a-f]{12}\.zip', c[2])
                or not re.fullmatch(r'[1-9][0-9]{0,9}', c[3]) or not all(re.fullmatch('[0-9a-f]{64}', x) for x in c[4:7]) or c[7:] and not EPOCH.fullmatch(c[7])
                or c[8:] and not APP.fullmatch(c[8])):
            raise Problem(f'{path}:{n}: not a manifest row (title ID, version, file, size, SHA-256, build digest, play digest, and from 0.2.0 on the baseline and '
                          'the minimum app version)')
        if c[0] in rows:
            raise Problem(f'{path}:{n}: {c[0]} has a row already')
        rows[c[0]] = dict(id=c[0], version=c[1], file=c[2], size=int(c[3]), sha256=c[4], build=c[5], play=c[6], **({'baseline': int(c[7])} if c[7:] else {}),
                          **({'min_app': c[8]} if c[8:] else {}))
    return dict(app=m[1], commit=m[2], line=lines[0]), rows


def manifest_text(line, rows):
    extra = [k for k in ('baseline', 'min_app') if any(k in r for r in rows.values())]
    return '\n'.join([line, MANIFEST_COLUMNS + ''.join('\t' + k for k in extra)]
                     + ['\t'.join(str(r[k]) for k in ('id', 'version', 'file', 'size', 'sha256', 'build', 'play', *extra) if k in r) for r in rows.values()]) + '\n'


def one_manifest(d):
    ms = sorted(p for p in Path(d).glob('kits-*.tsv') if not p.name.startswith(('kits-index-', 'kits-history')))
    if len(ms) != 1:
        raise Problem(f'{d}: {len(ms)} manifests (kits-<version>.tsv), one expected: run kits.py build')
    return ms[0]


def read_index(path):
    """The game index (kits-index-<version>.tsv): its app version, its first line and each game's row by title ID, a row being the game's NX_PROFILES line
    as Profile.parse reads it (title ID first, at least 5 columns). Problem when it is not well formed"""
    path = Path(path)
    text = path.read_text(encoding='utf-8')
    lines = text.split('\n')
    m = re.fullmatch(r'# build kit index\tformat 1\tapp (\S+)', lines[0])
    if not m or not text.endswith('\n'):
        raise Problem(f'{path}: not a format 1 game index ("# build kit index<TAB>format 1<TAB>app V", one row a line)')
    rows = {}
    for n, line in enumerate(lines[1:-1], 2):
        c = line.split('\t')
        if not ID.fullmatch(c[0]) or len(c) < 5:
            raise Problem(f'{path}:{n}: not a game\'s row (title ID first, at least 5 columns)')
        if c[0] in rows:
            raise Problem(f'{path}:{n}: {c[0]} has a row already')
        rows[c[0]] = line
    return m[1], lines[0], rows


def read_kit(path):
    """A kit's zip entries (ZipInfo, in order) and its files {name: bytes}"""
    try:
        with zipfile.ZipFile(path) as z:
            infos = z.infolist()
            return infos, {i.filename: z.read(i) for i in infos}
    except (zipfile.BadZipFile, OSError, EOFError) as e:
        raise Problem(f'{Path(path).name}: not a zip ({e})')


def kit_tsv(g, files, hashes=None, shaders=True):
    """kit.tsv as nxKits writes it for these files (every entry but kit.tsv), with the build digest (dm/games/), the play digest (profiles/) and the shader
    inputs digest (shader_inputs). hashes: the files' SHA-256s, their own when None; shaders=False: without the shader inputs row, which the files decide (kit_digest)"""
    names = sorted(files)
    hashes = hashes or {n: sha(files[n]) for n in names}
    digest = lambda part: sha(''.join(f'{n}\t{hashes[n]}\n' for n in names if n.startswith(part) and not is_delta(n)).encode('utf-8'))
    build, play = digest(KIT_GAMES), digest('profiles/')
    profile = files.get(f'profiles/{g}.profile.bin')
    head = ['format\t1', f'title_id\t{g}', f'profile_schema\t{profile[:8].hex() if profile else ""}', f'build\t{build}', f'play\t{play}']
    head += [f'shader_inputs\t{shader_inputs(g, files)}'] * shaders
    return '\n'.join(head + [f'file\t{n}\t{hashes[n]}' for n in names]) + '\n', build, play


def shader_inputs(g, files):
    """A kit's shader inputs digest from its own files, as build.gradle's shaderInputsOf makes it from the tree for the game index: a guest Vulkan game's lock
    (guest_spirv, guest_vulkan), else dmsh_chain.py's inputs (its shader tables and game.tsv's nvn_* and shader_* rows), which a library's inputs.tsv names.
    The app checks the pack's library and a newer kit against it (Pack.libraryProblem, Kits.fix)"""
    gd = f'{KIT_GAMES}{g}/'
    for key, form in (('guest_spirv', 'spirv'), ('guest_vulkan', 'vulkan')):
        rows = [line.rstrip('\t').split('\t')[1:] for line in files.get(gd + 'game.tsv', b'').decode('utf-8').splitlines() if line.startswith(key + '\t')]
        if rows:
            return f'{form}:' + (':'.join(rows[0]) if form == 'spirv' else rows[0][0])
    for p in ('dm/games', 'dm/gfx/tools'):
        if str(REPO / p) not in sys.path:
            sys.path.insert(0, str(REPO / p))
    before, sys.dont_write_bytecode = sys.dont_write_bytecode, True   # no dm/games/__pycache__: release-kits.sh wants dm/games as committed, ignored files too
    try:
        import dmsh_chain
        import game as profile
    finally:
        sys.dont_write_bytecode = before
    with tempfile.TemporaryDirectory() as t:
        d = Path(t) / g
        d.mkdir()
        (d / 'game.tsv').write_bytes(files.get(gd + 'game.tsv', b''))   # none (no kit nxKits makes): a profile of no rows
        for n in dmsh_chain.INPUT_TABLES:
            if gd + n in files:
                (d / n).write_bytes(files[gd + n])
        return dmsh_chain.inputs(profile.Game(d))


def kit_listing(path, g):
    """A kit's kit.tsv file rows {path: SHA-256} and its game.tsv"""
    _, files = read_kit(path)
    rows = [line.split('\t') for line in files.get('kit.tsv', b'').decode('utf-8').splitlines()]
    return {c[1]: c[2] for c in rows if c[0] == 'file' and len(c) == 3}, files.get(f'{KIT_GAMES}{g}/game.tsv', b'')


# ----- shader delta manifests (BUILD-KITS.md, "Shader updates")

DELTA = 'vk_delta.tsv'   # dm/games/<title ID>/vk_delta.tsv (dm/gfx/tools/vk_android_delta.py): each shader's library entry hash for one translator version
DELTA_TEXT = 'After an app update, only the shaders that changed are prepared again.'   # next's sentence for a version that brings only a new one
VK_HEADER = 'dm/gfx/nvn/dmsh_chain_vk.h'   # DMSH_VK_CHAIN: the translator version this tree's APK makes (build.gradle NX_DMSH_VK_CHAIN)


def is_delta(name):
    """Whether a kit file is its game's shader delta manifest, which neither the build nor the play digest counts: it shortens the shader update after an app
    update and changes no library (vk_android_build.py checks every kept entry against it), so a kit that only gains one asks no phone to rebuild (Kits.fix)"""
    return name.startswith(KIT_GAMES) and name.endswith('/' + DELTA)


def delta_only(a, b):
    """Two manifest rows of one game whose kits differ (their SHA-256) in the shader delta manifest alone: kit.tsv holds nothing the two digests do not cover"""
    return (a['build'], a['play']) == (b['build'], b['play'])


def kit_delta(repo, g, files):
    """What is wrong with a kit's shader delta manifest, [] without one. Every phone takes the kit, so the manifest must be hashes only (vk_android_delta.py
    manifest_problems: every line one of its fixed hex forms, so no path or name rides along) and of this game. One the phones of this tree cannot use (another
    translator version or other shader inputs: they translate every shader, as without one) is named on stderr and not refused, since a chain bump makes every
    manifest so until each is published again"""
    text = files.get(f'{KIT_GAMES}{g}/{DELTA}')
    if text is None:
        return []
    if str(REPO / 'dm/gfx/tools') not in sys.path:
        sys.path.insert(0, str(REPO / 'dm/gfx/tools'))
    import vk_android_delta   # this checkout's reader: the manifest's form is its code's
    try:
        m = vk_android_delta.parse_manifest(text.decode('utf-8'))
    except (UnicodeDecodeError, ValueError) as e:
        return [f'{g}: its {DELTA} is not hashes only: {e}']
    if m['game'] != g:
        return [f'{g}: its {DELTA} is of game {m["game"]}']
    header = repo / VK_HEADER
    if header.is_file():
        version = re.search(r'#define DMSH_VK_CHAIN "([0-9a-f]{12})"', header.read_text(encoding='utf-8'))
        r = subprocess.run([sys.executable, str(repo / 'dm/gfx/tools/dmsh_chain.py'), '--inputs'], env={**os.environ, 'DM_GAME': g}, capture_output=True, text=True)
        now = (version and version[1], r.stdout.strip())
        if r.returncode:   # no inputs digest: say why, rather than call the manifest stale
            print(f'kits.py: {g}: dmsh_chain.py --inputs failed, its {DELTA} is not compared: {(r.stderr.strip().splitlines() or ["exit " + str(r.returncode)])[-1]}', file=sys.stderr)
        elif (m['version'], m['inputs']) != now:
            print(f'kits.py: {g}: its {DELTA} is of shader version {m["version"]} and inputs {m["inputs"]}, this tree makes {now[0]} and {now[1] or "?"}: phones '
                  'translate every shader of the game until a new one is published (BUILD-KITS.md, "Shader updates")', file=sys.stderr)
    return []


# ----- verify

def check_kit(repo, d, row, r, seeds, generated, allow_dev_seeds):
    """What is wrong with one manifest row and its kit"""
    g, p = row['id'], Path(d) / row['file']
    if not p.is_file():
        return [f'{g}: the manifest names {row["file"]}, which is not there']
    out = []
    data = p.read_bytes()
    h = sha(data)
    if len(data) != row['size']:
        out.append(f'{g}: {p.name} has {len(data)} bytes, the manifest says {row["size"]}')
    if h != row['sha256']:
        out.append(f'{g}: {p.name} has SHA-256 {h}, the manifest says {row["sha256"]}')
    if len(data) > MAX_KIT:
        out.append(f'{g}: {p.name} has {len(data)} bytes, more than the app takes ({MAX_KIT >> 20} MB)')
    if p.name != f'kit-{g}-{h[:12]}.zip':
        out.append(f'{g}: {p.name} is not named kit-{g}-<first 12 of its SHA-256>.zip (kit-{g}-{h[:12]}.zip)')
    try:
        infos, files = read_kit(p)
    except Problem as e:
        return out + [f'{g}: {e}']
    names = [i.filename for i in infos]
    if len(set(names)) != len(names):
        out.append(f'{g}: {p.name} holds an entry twice')
    if names[:1] != ['kit.tsv']:
        out.append(f'{g}: kit.tsv is not its first entry')
    if any(i.is_dir() for i in infos) or any(i.date_time != KIT_TIME for i in infos):
        out.append(f'{g}: entries that nxKits does not write (a folder entry, or not the fixed time {KIT_TIME})')
    with zipfile.ZipFile(p) as z:
        if z.comment != KIT_COMMENT:
            out.append(f'{g}: its zip comment is {z.comment!r}, nxKits writes {KIT_COMMENT!r}')
    tsv = files.pop('kit.tsv', None)
    if tsv is None:
        return out + [f'{g}: no kit.tsv']
    lines = [line.split('\t') for line in tsv.decode('utf-8', 'replace').splitlines()]
    head = {c[0]: c[1] for c in lines if c[0] != 'file' and len(c) == 2}
    listed = {c[1]: c[2] for c in lines if c[0] == 'file' and len(c) == 3}
    if head.get('format') != '1':
        out.append(f'{g}: kit.tsv is not format 1')
    if head.get('title_id') != g:
        out.append(f'{g}: kit.tsv is of {head.get("title_id")!r}')
    for n in sorted(set(files) | set(listed)):
        if n not in listed:
            out.append(f'{g}: {n} is in the zip, not in kit.tsv')
        elif n not in files:
            out.append(f'{g}: kit.tsv lists {n}, the zip lacks it')
        elif sha(files[n]) != listed[n]:
            out.append(f'{g}: {n} does not have the SHA-256 kit.tsv gives it')
    want, build, play = kit_tsv(g, files)
    if tsv.decode('utf-8', 'replace') != want:
        out.append(f'{g}: kit.tsv is not what nxKits writes for these files')
    if build != row['build'] or play != row['play']:
        out.append(f'{g}: the manifest\'s build or play digest is not the kit\'s (build {build}, play {play})')
    prefix, play_names = f'{KIT_GAMES}{g}/', {f'profiles/{g}.{x}' for x in PLAY}
    out += [f'{g}: {n} is neither in the game\'s folder nor one of its play files' for n in sorted(files) if not n.startswith(prefix) and n not in play_names]
    out += [f'{g}: {n} is code, which only the APK brings' for n in sorted(files) if n.endswith(('.py', '.pyc'))]
    out += kit_delta(repo, g, files)
    out += table_problems(g, files)
    # the game's folder: exactly what a bundled tools.zip takes of it from this tree, but its code (kit entries use KIT_GAMES)
    bundled = {KIT_GAMES + path[len(TOOLS_GAMES):]: sha(f.read_bytes()) for path, f in tools_files(repo, g, 'bundled', r).items() if not path.endswith('.py')}
    out += [f'{g}: {x}' for x in compare(bundled, {n: sha(b) for n, b in files.items() if n.startswith(prefix)}, 'the tree (tools.zip)', 'the kit')]
    # the play files: profile.bin and seed always, programs with a vk_programs.bin
    for x in ('profile.bin', 'seed'):
        if f'profiles/{g}.{x}' not in files:
            out.append(f'{g}: no profiles/{g}.{x}')
    programs = repo / 'dm/games' / g / 'vk_programs.bin'
    if (f'profiles/{g}.programs' in files) != programs.is_file() or programs.is_file() and files[f'profiles/{g}.programs'] != programs.read_bytes():
        out.append(f'{g}: profiles/{g}.programs is not dm/games/{g}/vk_programs.bin')
    seed = files.get(f'profiles/{g}.seed')
    if g in seeds and seed is not None and sha(seed) != seeds[g] and not allow_dev_seeds:
        out.append(f'{g}: its seed is not the release\'s (peanuts/prewarm-sha256.tsv): build with PN_PREWARM_SEEDS=<the release seeds> (CONTRIBUTING.md)')
    if generated and (generated / f'{g}.profile.bin').is_file():
        for x in PLAY:
            f = generated / f'{g}.{x}'
            if (f'profiles/{g}.{x}' in files) != f.is_file() or f.is_file() and files[f'profiles/{g}.{x}'] != f.read_bytes():
                out.append(f'{g}: profiles/{g}.{x} is not the one the APK carries ({GENERATED})')
    return out


REWRITER_DIR = Path(__file__).resolve().parents[2] / 'dm/tools'   # this checkout's rewriter, whose reader a remote app's packer runs on the kit's tables


def table_problems(g, files):
    """The kit's patch tables (dm/games/<g>/patches.tsv: data, a kit carries them; a fix may change them) read with the rewriter's own strict reader
    (nso_match.read_patch_table) against the kit's game.tsv and the files its rows name, as the phone's packer reads them after Kits.place: what it refuses,
    and each named file the kit lacks, [] for none or a good one"""
    prefix = f'{KIT_GAMES}{g}/'
    tables, game = files.get(prefix + 'patches.tsv'), files.get(prefix + 'game.tsv')
    if tables is None:
        return []
    if game is None:
        return [f'{g}: its patches.tsv without its game.tsv, whose build rows it names']
    # the files its rows name (a variant's rows, a frame step's moved code): the rewriter reads them beside the table, and takes one that is missing for no
    # variant or no frame step, so a kit without one would build the game without it, silently
    out = [f'{g}: its patches.tsv names {n}, which the kit lacks' for n in sorted(table_files(tables.decode('utf-8', 'replace'))) if prefix + n not in files]
    if str(REWRITER_DIR) not in sys.path:
        sys.path.insert(0, str(REWRITER_DIR))
    import nso_match  # noqa: E402  (the rewriter's: no copy of its rules here)
    with tempfile.TemporaryDirectory() as t:
        for n, b in files.items():   # the game's whole folder as Kits.place puts it, so the reader checks each named file's pinned SHA-256 too
            if n.startswith(prefix) and '..' not in n.split('/'):
                (Path(t) / n[len(prefix):]).parent.mkdir(parents=True, exist_ok=True)
                (Path(t) / n[len(prefix):]).write_bytes(b)
        where = str(Path(t) / 'patches.tsv')
        try:
            nso_match.read_patch_table(where)
        except (nso_match.TableError, UnicodeDecodeError) as e:
            out.append(f'{g}: its patches.tsv is not one the rewriter reads ({str(e).replace(where, "patches.tsv").replace(t + os.sep, "")})')
    return out


def verify(repo, d, complete=False, only=(), allow_dev_seeds=False):
    """Every problem of the kits and the manifest in d, [] when they are right"""
    d = Path(d)
    m = one_manifest(d)
    head, rows = read_manifest(m)
    out = [] if m.name == f'kits-{head["app"]}.tsv' else [f'{m.name} is a manifest of {head["app"]}']
    r, seeds = rules(repo), prewarm(repo)
    default = d.resolve() == (repo / DIR).resolve()
    for row in rows.values():
        out += check_kit(repo, d, row, r, seeds, repo / GENERATED if default else None, allow_dev_seeds)
    out += stale(repo, d, rows)
    out += check_baselines(repo, d, head['app'], rows)
    out += check_min_app(repo, d, head['app'], rows)
    named = {row['file'] for row in rows.values()}
    out += [f'{z.name}: a kit no manifest row names' for z in sorted(d.glob('kit-*.zip')) if z.name not in named]
    if complete:
        release = release_games(repo)
        out += [f'{g}: a release game without a kit' for g in release if g not in rows]
        out += [f'{g}: a kit of a game the release does not have, and {x.split(": ", 1)[1]}' for g in rows if g not in release for x in added_problems(repo, [g])]
    out += [f'{g}: no kit' for g in only if g not in rows]
    index = d / f'kits-index-{head["app"]}.tsv'
    if not index.is_file():
        out.append(f'no {index.name}, the game index nxKits writes')
    else:
        try:
            app, _, games = read_index(index)
            out += [f'{index.name} is of {app}'] if app != head['app'] else []
            out += [f'{g}: no row in {index.name}' for g in rows if g not in games]
            out += [f'{g}: a row in {index.name}, no kit' for g in games if g not in rows]
            # a game the APK does not list: the app adds it (Kits.overlay) only from a row of the APK rows' shape whose code column is empty, and kits.py makes
            # none for a profile with code
            release, widths = set(release_games(repo)), {len(line.split('\t')) for line in games.values()}
            out += [f'{index.name}: rows of {len(widths)} shapes ({", ".join(map(str, sorted(widths)))} columns): the app adds no game from a row of another shape'] if len(widths) > 1 else []
            for g, line in games.items():
                if g in release:
                    continue
                c = line.split('\t')
                out += [f'{g}: in {index.name}: {x.split(": ", 1)[1]}' for x in added_problems(repo, [g])]
                if len(c) <= INDEX_CODE or c[INDEX_CODE]:
                    out.append(f'{g}: its row in {index.name} does not say its profile is data only (column {INDEX_CODE}): the app would not add it')
        except Problem as e:
            out.append(str(e))
    for baked, made in ((repo / BAKED, m), (repo / BAKED_INDEX, index)):
        if default and baked.is_file() and made.is_file() and baked.read_bytes() != made.read_bytes():
            out.append(f'{baked.relative_to(repo).as_posix()} (what a remote APK carries) is not {made.name}')
    return out


def build(repo, games, version, rerun=False):
    """./gradlew nxKits for these games with the fake pack engine (no stage needed): build/nxkits. A game the release APK does not list gets a kit and an index
    row only when its profile is data only (added_problems)"""
    bad = added_problems(repo, [g for g in games if g not in release_games(repo)])
    if bad:
        raise Problem('; '.join(bad))
    app = repo / 'android/app'
    gradlew = app / ('gradlew.bat' if os.name == 'nt' else 'gradlew')
    cmd = [str(gradlew), 'nxKits', '-PnxApp=peanuts', '-PnxPackEngine=fake', f'-PnxVersion={version}', '-PnxGames=' + ','.join(games)]
    seeds = [g for g in games if g in prewarm(repo)]
    if seeds and not os.environ.get('PN_PREWARM_SEEDS'):
        print(f'kits.py: PN_PREWARM_SEEDS is not set: {len(seeds)} games get a generated seed, not the release\'s, and verify refuses them '
              '(--allow-dev-seeds for a test on a phone)', file=sys.stderr)
    print('+ ' + ' '.join(cmd[1:] + (['--rerun-tasks'] if rerun else [])), flush=True)
    if subprocess.run(cmd + (['--rerun-tasks'] if rerun else []), cwd=app).returncode:
        raise Problem('nxKits failed')


def unsigned_kit(data, g, index_row=None, version='', source=UNSIGNED_SOURCE):
    """An UNSIGNED kit's bytes from a kit nxKits made: the same files, and kit.tsv with the rows the app shows in its question (version, source) and the
    game's index row (index: the app adds a game it does not list from it, Kits.unsignedInfo). Refused (Problem) for a kit with code: an unsigned kit is data only"""
    try:
        with zipfile.ZipFile(io.BytesIO(data)) as z:
            infos = z.infolist()
            files = {i.filename: z.read(i) for i in infos}
    except (zipfile.BadZipFile, OSError, EOFError) as e:
        raise Problem(f'{g}: not a zip ({e})')
    if 'kit.tsv' not in files:
        raise Problem(f'{g}: not a kit (no kit.tsv)')
    code = [n for n in files if n.endswith(('.py', '.pyc'))]
    if code:
        raise Problem(f'{g}: the kit holds code ({", ".join(code)}): an unsigned kit is data only')
    for what, value in (('version', version), ('source', source), ('index', index_row or '')):
        if '\n' in value or what != 'index' and '\t' in value:
            raise Problem(f'{g}: its {what} is not one line of text')
    rows = files['kit.tsv'].decode('utf-8').rstrip('\n').split('\n')
    rows = [r for r in rows if not r.startswith(('version\t', 'source\t', 'index\t'))]
    at = next((i for i, r in enumerate(rows) if r.startswith('file\t')), len(rows))
    extra = [f'version\t{version}'] * bool(version) + [f'source\t{source}'] * bool(source) + [f'index\t{index_row}'] * bool(index_row)
    tsv = ('\n'.join(rows[:at] + extra + rows[at:]) + '\n').encode('utf-8')
    b = io.BytesIO()
    with zipfile.ZipFile(b, 'w', zipfile.ZIP_DEFLATED) as z:
        z.comment = KIT_COMMENT
        for i in infos:
            info = zipfile.ZipInfo(i.filename, KIT_TIME)
            info.create_system, info.external_attr = 3, 0o644 << 16
            z.writestr(info, tsv if i.filename == 'kit.tsv' else files[i.filename], zipfile.ZIP_DEFLATED)
    return b.getvalue()


def make_unsigned(repo, d, games, out=None, source=UNSIGNED_SOURCE):
    """Each game's kit in d (what kits.py build made) as an unsigned kit into out (UNSIGNED_DIR): kit-<title ID>-unsigned.zip, with its version, source and index
    row. The paths written"""
    out = Path(out or Path(repo) / UNSIGNED_DIR)
    _, rows = read_manifest(one_manifest(d))
    head = read_manifest(one_manifest(d))[0]
    index = Path(d) / f'kits-index-{head["app"]}.tsv'
    lines = read_index(index)[2] if index.is_file() else {}
    out.mkdir(parents=True, exist_ok=True)
    made = []
    for g in games:
        if g not in rows:
            raise Problem(f'{g}: no kit in {d}')
        notes = game_notes(repo, g)
        data = unsigned_kit((Path(d) / rows[g]['file']).read_bytes(), g, lines.get(g), f'{notes[0]["version"]} unsigned' if notes else 'unsigned', source)
        p = out / f'kit-{g}-unsigned.zip'
        p.write_bytes(data)
        made.append(p)
    return made


def install_unsigned(repo, serial, only=(), src=None):
    """The unsigned kits (kits.py build --unsigned) into the phone's Download folder, each checked by its SHA-256, and the media scanner told, so the system file
    picker of Use a kit file… shows them. Never into an app's own files: the app takes an unsigned kit only with the player's yes"""
    src = Path(src or Path(repo) / UNSIGNED_DIR)
    kits = sorted(src.glob('kit-*-unsigned.zip'))
    kits = [k for k in kits if not only or k.name[4:20] in only]
    for g in only:
        if not any(k.name[4:20] == g for k in kits):
            raise Problem(f'{g}: no unsigned kit in {src} (kits.py build --unsigned --only {g})')
    if not kits:
        raise Problem(f'no unsigned kit in {src} (kits.py build --unsigned --only <title ID>)')
    for k in kits:
        to = f'{PHONE_DOWNLOAD}/{k.name}'
        adb(serial, 'push', str(k), to)
        if adb(serial, 'shell', 'sha256sum', to).split()[:1] != [sha(k.read_bytes())]:
            raise Problem(f'{to} on {serial} is not the file sent')
        adb(serial, 'shell', 'am', 'broadcast', '-a', 'android.intent.action.MEDIA_SCANNER_SCAN_FILE', '-d', f'file://{to}')
    return (f'{len(kits)} unsigned kits in {PHONE_DOWNLOAD} on {serial}: turn on Settings › App › Build kits › Allow unsigned build kits, then Use a kit file…, '
            'pick the kit and answer the question')


def twice(repo, games, version):
    """nxKits twice, every task rerun: the same tree must make the same bytes"""
    d = repo / DIR
    build(repo, games, version, rerun=True)
    with tempfile.TemporaryDirectory() as t:
        first = Path(t) / 'first'
        shutil.copytree(d, first)
        build(repo, games, version, rerun=True)
        a = {p.name: p.read_bytes() for p in first.iterdir()}
        b = {p.name: p.read_bytes() for p in d.iterdir()}
    return [f'{n}: not the same on the second run' for n in sorted(set(a) | set(b)) if a.get(n) != b.get(n)]


# ----- equivalence

def equivalence(repo, games):
    """For each game, a remote tools.zip's files of it with its kit placed over them exactly as Kits.place does (the kit's dm/games/<id>/ in place of the
    folder, whose .py files stay) against a bundled tools.zip's: every difference, [] when remote equals bundled. Both sides from the tree with
    build.gradle's rules"""
    r, out = rules(repo), []
    for g in games:
        files = walk(repo, g)
        if 'game.tsv' not in files:
            out.append(f'{g}: no dm/games/{g}/game.tsv')
            continue
        hashes = {f'{TOOLS_GAMES}{g}/{sub}': sha(f.read_bytes()) for sub, f in files.items()}
        prefix, kit_prefix = f'{TOOLS_GAMES}{g}/', f'{KIT_GAMES}{g}/'
        bundled = {p: hashes[p] for p in tools_files(repo, g, 'bundled', r, files)}
        placed = {p: hashes[p] for p in tools_files(repo, g, 'remote', r, files) if not p.startswith(prefix) or p.endswith('.py')}   # place keeps only the code
        placed.update({prefix + p[len(kit_prefix):]: hashes[prefix + p[len(kit_prefix):]] for p in kit_files(repo, g, r, files) if p.startswith(kit_prefix)})
        out += [f'{g}: {x}' for x in compare(bundled, placed, 'a bundled tools.zip', 'a remote one with the kit placed')]
        # the files its patches.tsv names are read beside it: both APKs must have each, or the game builds without its variant or frame step
        named = table_files(files['patches.tsv'].read_text(encoding='utf-8', errors='replace')) if 'patches.tsv' in files else {}
        for n in sorted(named):
            if n not in files:
                out.append(f'{g}: its patches.tsv names {n}, which dm/games/{g}/ lacks')
            elif prefix + n not in bundled or prefix + n not in placed:
                out.append(f'{g}: its patches.tsv names {n}, which build.gradle leaves out of ' + ('a bundled tools.zip' if prefix + n not in bundled else 'the kit'))
    return out


# ----- diff

def classify(a, b):
    return ('new' if a is None else 'gone' if b is None else 'unchanged' if a['sha256'] == b['sha256'] else 'delta only' if delta_only(a, b)
            else 'play only' if a['build'] == b['build'] else 'build')


def diff(repo, old, new, kit_dirs=()):
    """Lines: each game of either manifest and how it changed; with kits at hand the files that changed"""
    (_, ro), (_, rn) = read_manifest(old), read_manifest(new)
    find = lambda name: next((Path(k) / name for k in kit_dirs if (Path(k) / name).is_file()), None)
    out, count = [], {}
    for g in list(ro) + [g for g in rn if g not in ro]:
        a, b = ro.get(g), rn.get(g)
        kind = classify(a, b)
        count[kind] = count.get(kind, 0) + 1
        version = f'{a["version"]} to {b["version"]}' if a and b and a['version'] != b['version'] else (b or a)['version']
        out.append(f'{g}  {kind:<9}  {version:<14}  {game_name(repo, g)}'.rstrip())
        if kit_dirs and kind in ('build', 'play only', 'delta only'):
            pa, pb = find(a['file']), find(b['file'])
            if not pa or not pb:
                out.append(f'    ({", ".join(x["file"] for x, p in ((a, pa), (b, pb)) if not p)} not at hand)')
                continue
            la, lb = kit_listing(pa, g)[0], kit_listing(pb, g)[0]
            for p in sorted(set(la) | set(lb)):
                if la.get(p) != lb.get(p):
                    out.append(f'    {"added" if p not in la else "removed" if p not in lb else "changed":<8} {p}')
    out.append(', '.join(f'{count[k]} {k}' for k in ('unchanged', 'delta only', 'play only', 'build', 'new', 'gone') if k in count))
    return out


# ----- notes: a kit's versions (peanuts/kits/games/ and peanuts/kits/mods/, one shape)

def player_text(s):
    """What is wrong with a text as player words (UI-RULES: calm sentences, no separator glyphs, no dashes), or ''"""
    if not s or '\t' in s or '\n' in s:
        return 'empty, or holds a tab or a line break'
    if re.search('[·•–—]| - ', s):
        return 'a separator glyph or a dash'
    if '!' in s or not s.endswith('.'):
        return 'not sentences ending in a full stop'
    return ''


def version_key(version):
    return tuple(int(x) for x in version.split('.'))


def kit_notes(path, mod=False):
    """A kit's versions, newest first: {version, date, needs (a mod kit: its port level) or app and digest (a build kit: its app version, and the digest of its kit
    once it has one), notes: [(kind, text, authors, PRs)]}"""
    p = Path(path)
    lines = p.read_text(encoding='utf-8').split('\n')
    if lines[0] != NOTES_HEAD:
        raise Problem(f'{p.name}: the first line is not "{NOTES_HEAD}"')
    out = []
    for n, line in enumerate(lines[1:], 2):
        if not line or line.startswith('#'):
            continue
        c = line.split('\t')
        if c[0] == 'version' and len(c) > 3 and VERSION.fullmatch(c[1]) and re.fullmatch(r'\d{4}-\d{2}-\d{2}', c[2]) \
                and (len(c) == 4 and re.fullmatch(r'[1-9]\d?', c[3]) if mod else len(c) < 6 and re.fullmatch(r'\d+(\.\d+)+', c[3]) and re.fullmatch('([0-9a-f]{64})?', ''.join(c[4:]))):
            if out and version_key(c[1]) >= version_key(out[-1]['version']):
                raise Problem(f'{p.name}:{n}: {c[1]} is not older than {out[-1]["version"]} above it (newest first)')
            out.append(dict(version=c[1], date=c[2], notes=[], **(dict(needs=int(c[3])) if mod else dict(app=c[3], digest=''.join(c[4:])))))
        elif (c[0] in KINDS and out or c[0] == KNOWN and not out and not mod) and 2 <= len(c) <= 4:   # a known issue: above the versions (known_notes)
            c += [''] * (4 - len(c))
            why = player_text(c[1]) or ('' if re.fullmatch(AUTHORS, c[2]) else 'authors are GitHub logins with commas') or ('' if re.fullmatch(r'([1-9]\d*(,[1-9]\d*)*)?', c[3]) else 'PRs are numbers with commas')
            if why:
                raise Problem(f'{p.name}:{n}: {why}')
            if c[0] != KNOWN:
                out[-1]['notes'].append(tuple(c))
        else:
            raise Problem(f'{p.name}:{n}: not a row ({"" if mod else "known rows above the versions, "}"version <1.0.0> <YYYY-MM-DD> <{"port level" if mod else "app version> [<digest>]"}>", or {", ".join(KINDS)}, a text, authors and PRs)')
    if not out or any(not v['notes'] for v in out):
        raise Problem(f'{p.name}: no version, or one without a note')
    return out


def check_steps(versions):
    """What breaks the version rule of a build kit's notes (BUILD-KITS.md, "The versions"): the first is 1.0.0; new, game and not raise the middle number, the other
    kinds the last, and the first number only where builds break or a game version goes"""
    out, last = [], None
    for v in reversed(versions):
        k, kinds = version_key(v['version']), {x[0] for x in v['notes']}
        want = (1, 0, 0) if last is None else (last[0], last[1] + 1, 0) if kinds & {'new', 'game', 'not'} else (last[0], last[1], last[2] + 1)
        if k != want and (last is None or k != (last[0] + 1, 0, 0)):
            out.append(f'{v["version"]} should be {".".join(map(str, want))}, or {last[0] + 1}.0.0 for a break' if last else f'the first version is {v["version"]}, not 1.0.0')
        last = k
    return out


def known_notes(path):
    """A build kit's known issues, the known rows above its versions: [(text, authors, PRs)]; kit_notes checks them"""
    kit_notes(path)
    out = []
    for line in Path(path).read_text(encoding='utf-8').split('\n')[1:]:
        c = line.split('\t')
        if c[0] == 'version':
            break
        if c[0] == KNOWN:
            out.append(tuple((c + ['', ''])[1:4]))
    return out


def game_notes(repo, g):
    """A game's versions, newest first, [] without any"""
    p = Path(repo) / GAME_NOTES / f'{g}.tsv'
    return kit_notes(p) if p.is_file() else []


def history_text(repo, only=()):
    """The build kits' history as the app reads it (Kits.history, Kits.known): each game's known issues (no version: an app before them leaves them out), then a
    version row and its note rows for each version"""
    out = [HISTORY_HEAD]
    for p in sorted((Path(repo) / GAME_NOTES).glob('*.tsv')):
        if not only or p.stem in only:
            out += ['\t'.join([KNOWN, p.stem, '-', '-', *n]).rstrip('\t') for n in known_notes(p)]
        for v in game_notes(repo, p.stem) if not only or p.stem in only else []:
            out.append('\t'.join(['version', p.stem, '-', v['version'], v['date'], v['app']]))
            out += ['\t'.join(['note', p.stem, '-', v['version'], *n]).rstrip('\t') for n in v['notes']]
    return '\n'.join(out) + '\n'


def kit_digest(repo, g, files):
    """What a version of a game's kit stands for: the SHA-256 of kit.tsv, which names every file's SHA-256, with the release's seed where the game has one
    (peanuts/prewarm-sha256.tsv). So it does not depend on a JDK's deflate, and a kit built without the release's seeds has the release kit's digest"""
    hashes, seed = {n: sha(b) for n, b in files.items()}, prewarm(repo).get(g)
    if seed and f'profiles/{g}.seed' in hashes:
        hashes[f'profiles/{g}.seed'] = seed
    return sha(kit_tsv(g, files, hashes, shaders=False)[0].encode('utf-8'))


def stale(repo, d, rows):
    """What is wrong with the kits' versions: not the newest of the game's notes, no notes, or a kit that is not the one its newest version stands for"""
    out = []
    for g, row in rows.items():
        try:
            versions = game_notes(repo, g)
        except Problem as e:
            out.append(str(e))
            continue
        if not versions:
            out.append(f'{g}: no versions ({GAME_NOTES}/{g}.tsv): kits.py next --only {g}')
            continue
        out += [f'{g}: {x}' for x in check_steps(versions)]
        v, p = versions[0], Path(d) / row['file']
        if row['version'] != v['version']:
            out.append(f'{g}: the manifest says {row["version"]}, its notes {v["version"]}: run kits.py build again (nxKits reads {GAME_NOTES})')
        elif p.is_file():
            try:
                files = {n: b for n, b in read_kit(p)[1].items() if n != 'kit.tsv'}
            except Problem:
                continue   # no kit at all: check_kit says so
            if not v['digest']:
                out.append(f'{g}: {v["version"]} has no digest yet: kits.py stamp --only {g}')
            elif v['digest'] != kit_digest(repo, g, files):
                out.append(f'{g}: its kit is not the one {v["version"]} stands for: a change is a new version (kits.py next --only {g})')
    return out


def stamp(repo, d, only=(), again=False):
    """The digest of each game's kit into the newest version of its notes. One that stands for another kit already is left, and named: a change is a new version.
    again: replaced (before the first publish, when no player has the version yet)"""
    _, rows = read_manifest(one_manifest(d))
    n, left = 0, []
    for g in only or rows:
        if g not in rows:
            raise Problem(f'{g}: no kit in {d}')
        versions = game_notes(repo, g)
        if not versions:
            left.append(f'{g}: no versions: kits.py next --only {g}')
            continue
        v = versions[0]
        h = kit_digest(repo, g, {x: b for x, b in read_kit(Path(d) / rows[g]['file'])[1].items() if x != 'kit.tsv'})
        if v['digest'] == h:
            continue
        if v['digest'] and not again:
            left.append(f'{g}: {v["version"]} stands for another kit: a change is a new version (kits.py next --only {g})')
            continue
        p = repo / GAME_NOTES / f'{g}.tsv'
        row = '\t'.join(['version', v['version'], v['date'], v['app']])
        text = p.read_text(encoding='utf-8')
        p.write_text(re.sub(r'(?m)^' + re.escape(row) + r'(\t[0-9a-f]{64})?$', row + '\t' + h, text, count=1), encoding='utf-8', newline='\n')
        n += 1
    return n, left


def builds(game_tsv):
    """game.tsv's build rows as {version tag: the version players read}, of those the app offers (android_builds)"""
    out, offered = {}, None
    for line in game_tsv.decode('utf-8', 'replace').splitlines():
        c = line.split('\t')
        if c[0] == 'build' and len(c) > 1:
            out[c[1]] = c[2] if len(c) > 2 and re.fullmatch(r'\d+(\.\d+)+', c[2]) else c[1]
        if c[0] == 'android_builds':
            offered = set(c[1:])
    return {k: v for k, v in out.items() if offered is None or k in offered}


def change(changed, old_game, new_game):
    """The kind and the sentence of a game's next version. changed: the paths of its folder that changed ([] when only its play files did). A version gained comes
    first: its shader list changes with it, and players look for their version. Both are only a first draft: whoever writes the version puts it in better words"""
    names = lambda d: f'{"s" if len(d) > 1 else ""} {" and ".join(d)}'
    was, now = builds(old_game), builds(new_game)
    if lost := [v for k, v in was.items() if k not in now]:
        return 'not', f'Builds version{names(lost)} no more.'
    if gained := [v for k, v in now.items() if k not in was]:
        return 'game', f'Builds version{names(gained)} too.'
    if set(changed) & set(SHADER_TABLES):
        return 'shaders', 'New shader list.'
    if changed and set(changed) <= {DELTA}:
        return 'shaders', DELTA_TEXT
    return 'fixed', 'Changes to how the game runs.' if not changed else 'Updated build files.'


def people(repo, commits):
    """The GitHub logins of who wrote these commits, and their pull requests. A login comes from a GitHub noreply address, else from GitHub (gh), else the author is
    left out and named on stderr; who only landed a commit (its committer) is no author of it"""
    authors, prs = [], []
    login = lambda mail: (re.fullmatch(r'(?:\d+\+)?([A-Za-z0-9-]+)@users\.noreply\.github\.com', mail) or [None, None])[1]

    def ask(path, jq):
        """gh api's answer, split; nothing without gh, and nothing when the call fails, which stderr says: its error output is no login and no pull request"""
        if not shutil.which('gh'):
            return []
        r = subprocess.run(['gh', 'api', path, '--jq', jq], cwd=repo, capture_output=True, text=True)
        if r.returncode:
            why = (r.stderr.strip() or r.stdout.strip() or f'exit {r.returncode}').splitlines()[0]
            print(f'kits.py: gh api {path} failed ({why}): nothing from GitHub for it', file=sys.stderr)
            return []
        return r.stdout.split()
    for c in commits:
        mail, committer, subject, also = git(repo, 'show', '-s', '--format=%ae%n%ce%n%s%n%(trailers:key=Co-authored-by,valueonly,separator=%x09)', c).split('\n')[:4]
        base = 'repos/{owner}/{repo}/commits/' + c
        who = [login(mail) or next(iter(ask(base, '.author.login // empty')), None)]
        who += [login(m) for m in re.findall('<([^>]+)>', also) if m != committer]
        if who[0] is None:
            print(f'kits.py: the author of {c[:9]} has no known GitHub login: add it by hand', file=sys.stderr)
        authors += [x for x in who if x and x not in authors]
        prs += [x for x in re.findall(r'\(#(\d+)\)', subject) + ask(base + '/pulls', '.[].number') if x not in prs]
    return authors, prs


def git(repo, *args):
    r = subprocess.run(['git', *args], cwd=repo, capture_output=True, text=True, encoding='utf-8', errors='replace')
    if r.returncode:
        raise Problem(f'git {args[0]}: {r.stderr.strip()}')
    return r.stdout


def next_versions(repo, d, games, date=None):
    """A version on top of the notes of each game whose folder changed since its newest version, or whose kit in d is not the one that version stands for: a draft
    with the kind, the sentence, the authors and the pull requests from the commits, to be put in better words before it is committed"""
    out, date = [], date or datetime.date.today().isoformat()
    kit_skip = rules(repo)['skip_top']   # build.gradle's nxKits skip list (README.md, the seeds, pc_build.tsv)
    rows = read_manifest(one_manifest(d))[1] if Path(d).is_dir() and list(Path(d).glob('kits-[0-9]*.tsv')) else {}
    for g in games:
        p, folder = repo / GAME_NOTES / f'{g}.tsv', f'dm/games/{g}'
        versions = game_notes(repo, g)
        since = git(repo, 'log', '-1', '--format=%H', '--', f'{GAME_NOTES}/{g}.tsv').strip() if versions else ''
        span = [f'{since}..HEAD'] if since else []
        skip = lambda f: f.endswith(('README.md', '.py')) or f.startswith('mod_ports/') or f in kit_skip   # what no kit carries
        commits, changed = [], set()
        for c in git(repo, 'log', '--reverse', '--format=%H', *span, '--', folder).split():
            files = [f[len(folder) + 1:] for f in git(repo, 'diff-tree', '--root', '-r', '--no-commit-id', '--name-only', c, '--', folder).split('\n') if f]
            if [f for f in files if not skip(f)]:
                commits.append(c)
                changed |= {f for f in files if not skip(f)}
        other = [x for x in stale(repo, d, {g: rows[g]} if g in rows else {}) if 'stands for' in x]
        if versions and (not commits and not other or git(repo, 'status', '--porcelain', '--', f'{GAME_NOTES}/{g}.tsv').strip()):
            continue   # nothing changed, or a version is being written already
        show = lambda at: subprocess.run(['git', 'show', f'{at}:{folder}/game.tsv'], cwd=repo, capture_output=True).stdout
        new = (repo / folder / 'game.tsv').read_bytes()
        if versions:
            last = version_key(versions[0]['version'])
            kind, text = change(changed, show(since), new)
            v = (last[0] + 1, 0, 0) if kind == 'not' else (last[0], last[1] + 1, 0) if kind == 'game' else (last[0], last[1], last[2] + 1)
            notes = baseline_notes(g, changed, show(since), new, (kind, text))
        else:
            names = list(builds(new).values())
            kind, text, v = 'new', f'Builds version{"s" if len(names) > 1 else ""} {" and ".join(names)}.', (1, 0, 0)
            notes = [(kind, text)]
        authors, prs = people(repo, commits)
        head = ['\t'.join(['version', '.'.join(map(str, v)), date, version_of(repo)])] + ['\t'.join([k, t, ','.join(authors), ','.join(prs)]).rstrip('\t') for k, t in notes]
        old = p.read_text(encoding='utf-8').split('\n', 1)[1] if versions else ''
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text('\n'.join([NOTES_HEAD, *head]) + '\n' + old, encoding='utf-8', newline='\n')
        out.append(f'{g} {head[0].split(chr(9))[1]}: {" ".join(t for _, t in notes)} ({", ".join(authors) or "no author found"})')
    return out


def published(new, old, history=None, repo=REPO):
    """What breaks "a published version never changes": a game whose version a published manifest (old) gives another kit, and a published version (history, the
    published kits-history.tsv) the tree's notes no longer have"""
    out, (_, rows) = [], read_manifest(new)
    for m in old:
        for g, r in read_manifest(m)[1].items():
            if g in rows and rows[g]['version'] == r['version'] and (rows[g]['build'], rows[g]['play']) != (r['build'], r['play']):
                out.append(f'{g}: {r["version"]} is published with another kit ({Path(m).name}): a change is a new version (kits.py next --only {g})')
    if history:
        have = set(x for x in history_text(repo).split('\n') if x.startswith('version\t'))
        have = {tuple(x.split('\t')[1:4]) for x in have}
        out += [f'{x.split(chr(9))[1]}: {x.split(chr(9))[3]} is published and not in {GAME_NOTES}' for x in Path(history).read_text(encoding='utf-8').split('\n')
                if x.startswith('version\t') and tuple(x.split('\t')[1:4]) not in have]
    return out


# ----- baselines: the default-gate epoch each game's kit was checked at (BUILD-KITS.md, "Baselines")

EPOCH = re.compile('0|[1-9][0-9]{0,5}')   # a baseline, as game.py takes it


def game_baseline(game_tsv, where='game.tsv'):
    """A game.tsv's (bytes) baseline as game.py reads the key: its first baseline row, 0 without one; Problem when that is not an epoch"""
    for line in game_tsv.decode('utf-8', 'replace').splitlines():
        c = line.split('\t')
        if line.strip() and not line.lstrip().startswith('#') and c[0].strip() == 'baseline':
            v = '\t'.join(x.strip() for x in c[1:])
            if not EPOCH.fullmatch(v):
                raise Problem(f'{where}: baseline {v!r} is not an epoch, a whole number from 0')
            return int(v)
    return 0


def has_baselines(app):
    """Whether a manifest of this app version names each kit's baseline (build.gradle nxKits): from 0.2.0 on, whose lines have kits releases of their own. A 0.1.x
    manifest keeps its seven columns, since the 0.1.x kits.py (release-kits.sh of a fix) reads every manifest of the kits release and takes no other row"""
    m = re.match(r'(\d+)\.(\d+)', app)
    return bool(m) and (int(m[1]), int(m[2])) >= (0, 2)


def check_baselines(repo, d, app, rows):
    """What is wrong with the kits' baselines: one below the release's floor F, the newest retired default-gate epoch (each kit's game.tsv's), and from 0.2.0 on a
    manifest row without one or with another than its kit's. Above E is game.py's: it refuses that baseline in the build, and E never falls. Below F it lets a
    game without a baseline row (0) through, and a gate that retires later changes no game.tsv, so nxGenericProfiles does not run game.py again"""
    if str(REPO / 'dm/tools') not in sys.path:
        sys.path.insert(0, str(REPO / 'dm/tools'))   # here, not at the top: the subcommands that check no floor run without dm/tools
    import env_switches  # the default gates' table and the window F to E (peanuts-docs/development/development.md "Default gates")
    floor, out = env_switches.window(repo)[0], []
    for g, row in rows.items():
        b = row.get('baseline')
        if (b is None) == has_baselines(app):
            out.append(f'{g}: its manifest row has no baseline: run kits.py build again (nxKits writes it from game.tsv)' if b is None else
                       f'{g}: its manifest row has a baseline, which a manifest of {app} has not (the tools of {app} read seven columns)')
        try:
            files = read_kit(Path(d) / row['file'])[1]
        except Problem:
            continue   # no kit, or not a zip: check_kit says so
        try:
            kit = game_baseline(files.get(f'{KIT_GAMES}{g}/game.tsv', b''), f'{g}: its kit\'s game.tsv')
        except Problem as e:
            out.append(str(e))
            continue
        if b is not None and b != kit:
            out.append(f'{g}: the manifest says baseline {b}, its kit\'s game.tsv {kit}')
        if kit < floor:
            out.append(f'{g}: baseline {kit} is below this release\'s default-gate floor {floor} ({env_switches.RETIRED}): the old defaults it keeps are gone, raise its baseline in a new version')
    return out


def baseline_notes(g, changed, old_game, new_game, note):
    """The notes of a game's next version: note, and a changed row when its baseline rose (it takes the newer default of each default gate in between that it does not
    hold); that row in note's place when the rise is all that changed"""
    was, now = game_baseline(old_game, f'{g}: game.tsv before'), game_baseline(new_game, f'{g}: game.tsv')
    if now <= was:
        return [note]
    rest = lambda b: [line for line in b.decode('utf-8', 'replace').splitlines() if line.split('\t')[0].strip() != 'baseline']
    row = ('changed', 'Takes the app\'s newer defaults.')
    return [row] if note[0] == 'fixed' and set(changed) == {'game.tsv'} and rest(old_game) == rest(new_game) else [note, row]


# ----- the minimum app version: the oldest app of the kit's line that reads everything the kit holds (BUILD-KITS.md, "Minimum app version")

def app_key(v):
    """An app version as numbers to compare (X, Y, Z, W), None when it is not one (a bring-up build's 0.1-bringup)"""
    m = re.match(r'(\d{1,6})\.(\d{1,6})(?:\.(\d{1,6}))?(?:\.(\d{1,6}))?(?!\d)', v or '')
    return tuple(int(x or 0) for x in m.groups()) if m else None


def app_text(k):
    return '.'.join(map(str, k[:3] if not k[3] else k))


def read_firsts(repo):
    """FIRSTS as {(what, name): first app version}: patch_format, patch_row, binding_key and patch_rule for what the patch table reader takes (nso_match.read_patch_table),
    profile_schema for the first 8 bytes of a profile.bin (its magic and schema, the host's profile_rt.c reads one schema only); Problem when not well formed"""
    p = Path(repo) / FIRSTS
    lines = p.read_text(encoding='utf-8').split('\n') if p.is_file() else []
    if not lines or lines[0] != FIRSTS_HEAD:
        raise Problem(f'{FIRSTS}: no list of first app versions ("{FIRSTS_HEAD}" first)')
    out = {}
    for n, line in enumerate(lines[1:], 2):
        if not line or line.startswith('#'):
            continue
        c = line.split('\t')
        if len(c) != 3 or c[0] not in ('patch_format', 'patch_row', 'binding_key', 'patch_rule', 'profile_schema') or not c[1] or not APP.fullmatch(c[2]) or (c[0], c[1]) in out:
            raise Problem(f'{FIRSTS}:{n}: not a row (patch_format, patch_row, binding_key, patch_rule or profile_schema, its name, the first app version X.Y.Z), or a second one')
        out[(c[0], c[1])] = c[2]
    return out


def reader_knows(repo):
    """What this tree's patch table reader takes, as (what, name): its format, its row kinds, the keys of a binding row and the rules a rule row names. Read
    from the source (dm/tools/nso_match.py: PATCH_TABLE_FORMAT, BINDING_KEYS, PATCH_RULES, read_patch_table's kinds), so a new kind has its first app version
    before a kit uses it"""
    import ast
    tree = ast.parse((Path(repo) / 'dm/tools/nso_match.py').read_text(encoding='utf-8'))
    const = {t.id: n.value for n in tree.body if isinstance(n, ast.Assign) for t in n.targets if isinstance(t, ast.Name)}
    fn = next(n for n in tree.body if isinstance(n, ast.FunctionDef) and n.name == 'read_patch_table')
    want = next(n.value for n in ast.walk(fn) if isinstance(n, ast.Assign) and any(isinstance(t, ast.Name) and t.id == 'want' for t in n.targets))
    kinds = ['binding'] + [ast.literal_eval(k) for k in want.keys]
    return ({('patch_format', ast.literal_eval(const['PATCH_TABLE_FORMAT']))} | {('patch_row', k) for k in kinds}
            | {('binding_key', k) for k in ast.literal_eval(const['BINDING_KEYS'])} | {('patch_rule', r) for r in ast.literal_eval(const['PATCH_RULES'])})


def kit_holds(g, files):
    """What of FIRSTS a kit's files hold, as (what, name): its patches.tsv's format, row kinds, binding keys and rules, and its profile.bin's form"""
    out = set()
    tables, profile = files.get(f'{KIT_GAMES}{g}/patches.tsv'), files.get(f'profiles/{g}.profile.bin')
    first = True
    for line in (tables or b'').decode('utf-8', 'replace').split('\n'):
        if not line.strip() or line.startswith('#'):
            continue
        k, *c = line.split('\t')
        if first:
            if k != 'format' or not c:
                raise Problem(f'{g}: its patches.tsv does not start with its format row')
            out.add(('patch_format', c[0]))
            first = False
            continue
        out.add(('patch_row', k))
        if k == 'binding':
            out |= {('binding_key', x.split('=', 1)[0]) for x in c}
        elif k == 'rule' and c:
            out.add(('patch_rule', c[0]))
    if profile:
        out.add(('profile_schema', profile[:8].hex()))
    return out


def min_app(version, holds, firsts, g=''):
    """The minimum app version of a kit of a release of version: the highest of its line's first version (X.Y.0) and the first versions of what it holds. The line's,
    not the release's, so a kit fix built on a later tree of the line still reaches every app of the line that reads it. Problem for what FIRSTS lacks"""
    k = app_key(version)
    if k is None:
        raise Problem(f'{version}: no X.Y app version, so no line')
    missing = sorted(holds - firsts.keys())
    if missing:
        raise Problem(f'{g + ": " if g else ""}{", ".join(w + " " + n for w, n in missing)}: not in {FIRSTS}, so no app version is known to read it: add its first app version')
    return app_text(max([(k[0], k[1], 0, 0)] + [app_key(firsts[h]) for h in holds]))


def check_min_app(repo, d, app, rows):
    """What is wrong with the minimum app versions: from 0.2.0 on each manifest row names its kit's (min_app), none before; FIRSTS names exactly what the tree's reader
    takes (and the profile forms); each kit holds only what FIRSTS names"""
    firsts, out = read_firsts(repo), []
    knows = reader_knows(repo)
    reader = {h for h in firsts if h[0] != 'profile_schema'}
    out += [f'{FIRSTS}: the patch table reader takes {w} {n}, which has no row: add its first app version' for w, n in sorted(knows - reader)]
    out += [f'{FIRSTS}: {w} {n}, which the patch table reader does not take' for w, n in sorted(reader - knows)]
    for g, row in rows.items():
        m = row.get('min_app')
        if (m is None) == has_baselines(app):
            out.append(f'{g}: its manifest row has no minimum app version: run kits.py build again (nxKits writes it)' if m is None else
                       f'{g}: its manifest row has a minimum app version, which a manifest of {app} has not (the tools of {app} read seven columns)')
        if not has_baselines(app):
            continue   # a 0.1.x manifest names none, and no 0.1 app reads one
        try:
            files = read_kit(Path(d) / row['file'])[1]
        except Problem:
            continue   # no kit, or not a zip: check_kit says so
        try:
            want = min_app(app, kit_holds(g, files), firsts, g)
        except Problem as e:
            out.append(str(e))
            continue
        if m is not None and m != want:
            out.append(f'{g}: the manifest says minimum app version {m}, its kit {want}')
    return out


def min_apps(repo, d, version):
    """Each kit's minimum app version in d (nxKits' kits, before its manifest): title ID, version, for nxKits to write the column"""
    firsts = read_firsts(repo)
    out = []
    for z in sorted(Path(d).glob('kit-*.zip')):
        g = z.name[4:20]
        out.append(f'{g}\t{min_app(version, kit_holds(g, read_kit(z)[1]), firsts, g)}')
    return out


# ----- signing

def openssl(*args):
    try:
        r = subprocess.run(['openssl', *[str(a) for a in args]], capture_output=True, text=True)
    except FileNotFoundError:
        raise Problem('signing needs openssl, which is not installed')
    if r.returncode:
        raise Problem(f'openssl {args[0]}: {r.stderr.strip()}')


def keygen(repo, private):
    """A new signing key (ECDSA P-256): the private half to private, never inside the repository, the public half to peanuts/kits/signing-key.pub"""
    private = Path(private).resolve()
    if private.exists():
        raise Problem(f'{private} exists: a key is never overwritten')
    if Path(repo).resolve() in private.parents:
        raise Problem('the private key must not be inside the repository: whoever publishes the kits keeps it')
    (Path(repo) / SIGNING_KEY).parent.mkdir(parents=True, exist_ok=True)
    openssl('ecparam', '-name', 'prime256v1', '-genkey', '-noout', '-out', private)
    openssl('ec', '-in', private, '-pubout', '-out', Path(repo) / SIGNING_KEY)
    return Path(repo) / SIGNING_KEY


def sign(repo, private, files):
    """<file>.sig for each file (ECDSA P-256 over SHA-256, as Kits.signed checks it), each checked with peanuts/kits/signing-key.pub: a private key that
    is not its pair is refused, since no app would take the files"""
    pub = Path(repo) / SIGNING_KEY
    if not pub.is_file():
        raise Problem(f'no {SIGNING_KEY}: the public key a remote APK carries (kits.py keygen)')
    for f in files:
        openssl('dgst', '-sha256', '-sign', private, '-out', f'{f}.sig', f)
        try:
            openssl('dgst', '-sha256', '-verify', pub, '-signature', f'{f}.sig', f)
        except Problem:
            Path(f'{f}.sig').unlink(missing_ok=True)
            raise Problem(f'{f}: the signature does not check with {SIGNING_KEY}, so the private key is not its pair and no app would take the file')
    return len(files)


def merge(published, new, only):
    """A fix of these games: the published manifest's rows with theirs from the new one, under the new head. Likewise a game index; published None for an
    index when none is published: then only these games' rows (the app keeps its own row of every other game)"""
    if Path(new).read_text(encoding='utf-8').startswith('# build kit index\t'):
        an, line, rn = read_index(new)
        ap, _, rp = read_index(published) if published else (an, line, {})
        if ap != an:
            raise Problem(f'{published} is of {ap}, {new} of {an}')
        for g in only:
            if g not in rn:
                raise Problem(f'{g}: not in {new}')
            rp[g] = rn[g]
        return '\n'.join([line] + list(rp.values())) + '\n'
    if not published:
        raise Problem('a fix\'s manifest needs the published one')
    (hp, rp), (hn, rn) = read_manifest(published), read_manifest(new)
    if hp['app'] != hn['app']:
        raise Problem(f'{published} is of {hp["app"]}, {new} of {hn["app"]}')
    for g in only:
        if g not in rn:
            raise Problem(f'{g}: not in {new}')
        rp[g] = rn[g]
    for k, what in (('baseline', 'a baseline'), ('min_app', 'a minimum app version')):
        if len({k in r for r in rp.values()}) > 1:
            raise Problem(f'{published} and {new}: rows with and without {what}, which no manifest has (build the fix from the release\'s tree)')
    return manifest_text(hn['line'], rp)


# ----- install

def adb(serial, *args):
    r = subprocess.run(['adb', '-s', serial, *args], capture_output=True, text=True)
    if r.returncode:
        raise Problem(f'adb {" ".join(args)}: {(r.stderr or r.stdout).strip()}')
    return r.stdout


def install(repo, d, serial, only=(), app=TEST_APP):
    """The kits (only these games' with only), the whole manifest and the game index into a test app's cache, files/peanuts/kits/<sha256>.zip, manifest.tsv
    and index.tsv, as Kits.fetch and Kits.refresh leave them: the app builds with them and fetches nothing it has, and from its next start lists the games
    the index adds (Kits.overlay). The test app's version must be the manifest's (Kits.manifest). Never the Peanuts Native app"""
    if app == RELEASE_APP or not re.fullmatch(r'dev\.nxnative\.android\.[a-z][a-z0-9.]*', app):
        raise Problem(f'{app}: kits.py installs into a test app only (dev.nxnative.android.<suffix>), never the Peanuts Native app')
    m = one_manifest(d)
    head, rows = read_manifest(m)
    for g in only:
        if g not in rows:
            raise Problem(f'{g}: no kit in {d}')
    v = re.search(r'versionName=(\S+)', adb(serial, 'shell', 'dumpsys', 'package', app))
    if not v:
        raise Problem(f'{app} is not installed on {serial}')
    if v[1] != head['app']:
        raise Problem(f'the test app is {v[1]}, the kits are for {head["app"]}: the app takes a manifest of its own version only (kits.py build --version {v[1]})')
    adb(serial, 'shell', 'run-as', app, 'mkdir', '-p', 'files/peanuts/kits')

    def put(src, name, want):
        tmp = f'/data/local/tmp/pn-{name}'
        adb(serial, 'push', str(src), tmp)
        try:
            adb(serial, 'shell', 'run-as', app, 'cp', tmp, f'files/peanuts/kits/{name}')
        finally:
            adb(serial, 'shell', 'rm', '-f', tmp)
        got = adb(serial, 'shell', 'run-as', app, 'sha256sum', f'files/peanuts/kits/{name}').split()[:1]
        if got != [want]:
            raise Problem(f'files/peanuts/kits/{name} on {serial} is not the file sent')
    games = list(only) or list(rows)
    for g in games:
        put(Path(d) / rows[g]['file'], rows[g]['sha256'] + '.zip', rows[g]['sha256'])
    put(m, 'manifest.tsv', sha(m.read_bytes()))
    index = Path(d) / f'kits-index-{head["app"]}.tsv'
    if index.is_file():
        put(index, 'index.tsv', sha(index.read_bytes()))
    return f'{len(games)} kits, {m.name}{" and " + index.name if index.is_file() else ""} in {app} on {serial} (force-stop the app: it reads the index at its start)'


# ----- mod kits (BUILD-KITS.md, "Mod kits"): the tree

def mod_recipes(repo, only=()):
    """Every port of the tree: (title ID, port, its recipe's path)"""
    return [(p.parts[-3], p.stem, p) for p in sorted((Path(repo) / 'dm/games').glob('*/mod_ports/*.tsv')) if not only or p.parts[-3] in only]


def mod_rows(text):
    """A recipe's rows as ModPort.parse reads them: '#' starts a comment, tab-separated"""
    out = []
    for line in text.split('\n'):
        line = line.split('#', 1)[0].replace('\r', '')
        if line.strip():
            out.append([c.strip() for c in line.split('\t')])
    return out


def mod_levels(repo):
    """ModPort.ROWS: the row kinds each port level brought, the first level's first"""
    m = re.search(r'ROWS = \{([^}]*)\};', (Path(repo) / MOD_PORT_JAVA).read_text(encoding='utf-8'))
    if not m:
        raise Problem(f'{MOD_PORT_JAVA}: no ROWS = {{...}}: the row kinds of each port level')
    return [set(x.split()) for x in re.findall(r'"([^"]*)"', m[1])]


def mod_level_of(repo, text):
    """The lowest port level whose app can run the recipe's rows"""
    need = 1
    kinds = mod_levels(repo)
    for c in mod_rows(text):
        at = next((n for n, k in enumerate(kinds, 1) if c[0] in k), None)
        if at is None:
            raise Problem(f'no port level has the row kind {c[0]} ({MOD_PORT_JAVA} ROWS)')
        need = max(need, at)
    return need


def mod_unsafe(path):
    """Why a path is none a port may write (ModPort.data), or '': a port brings files of the game's RomFS, never code"""
    if not path.startswith('romfs/') or '\\' in path or any(x in ('', '.', '..') for x in path.rstrip('/').split('/')):
        return 'outside romfs/'
    low = path.lower()
    if low.startswith('romfs/skyline/') or re.search(r'\.(nro|nso|npdm|nsp|so|py|ips|elf|dll)$', low):
        return 'code'
    return ''


def mod_notes(repo, title, port):
    """A port's versions, newest first (kit_notes)"""
    p = Path(repo) / MOD_NOTES / f'{title}-{port}.tsv'
    if not p.is_file():
        raise Problem(f'{MOD_NOTES}/{p.name}: every port needs its versions and their notes')
    return kit_notes(p, mod=True)


# ----- mod kits: a kit and the list

def mod_entry(title, port):
    return f'{KIT_GAMES}{title}/mod_ports/{port}.tsv'


def mod_kit_tsv(title, port, version, needs, recipe):
    return (f'format\t1\nkind\tmod\ntitle_id\t{title}\nport\t{port}\nversion\t{version}\nneeds\t{needs}\nfile\t{mod_entry(title, port)}\t{sha(recipe)}\n').encode()


def mod_zip(title, port, version, needs, recipe):
    """A kit's bytes: kit.tsv and the recipe, stored, with fixed times, so the same recipe makes the same bytes on every computer"""
    b = io.BytesIO()
    with zipfile.ZipFile(b, 'w', zipfile.ZIP_STORED) as z:
        z.comment = KIT_COMMENT
        for name, data in (('kit.tsv', mod_kit_tsv(title, port, version, needs, recipe)), (mod_entry(title, port), recipe)):
            i = zipfile.ZipInfo(name, KIT_TIME)
            i.create_system = 3
            i.external_attr = 0o644 << 16
            z.writestr(i, data)
    return b.getvalue()


def mod_list_text(kits, mods, notes):
    """The list: each port's kits, newest first; its mod's name and how the app knows it (so a mod is known before its kit is here); the notes"""
    out = [MOD_HEAD]
    for r in sorted(kits, key=lambda r: (r['title'], r['port'], [-x for x in version_key(r['version'])])):
        out.append('\t'.join(['kit', r['title'], r['port'], r['version'], r['date'], str(r['needs']), r['file'], str(r['size']), r['sha256']]))
    out += ['\t'.join(r) for r in mods]
    out += ['\t'.join(['note', *n] if len(n) > 1 else n).rstrip('\t') for n in notes]
    return '\n'.join(out) + '\n'


def mod_read_list(path):
    """A list's kit rows, its mod and match rows and its note rows, as ModKits.parse reads it; Problem when it is not well formed"""
    path = Path(path)
    lines = path.read_text(encoding='utf-8').split('\n')
    if lines[0] != MOD_HEAD or lines[-1]:
        raise Problem(f'{path}: not a format 1 mod kit list')
    kits, mods, notes, later = [], [], [], []
    for n, line in enumerate(lines[1:-1], 2):
        c = line.split('\t')
        ok = len(c) > 3 and ID.fullmatch(c[1]) and MOD_PORT.fullmatch(c[2])
        if ok and c[0] == 'kit' and len(c) == 9 and VERSION.fullmatch(c[3]) and re.fullmatch(r'\d{4}-\d{2}-\d{2}', c[4]) and re.fullmatch(r'[1-9]\d?', c[5]) \
                and re.fullmatch('[0-9a-f]{64}', c[8]) and c[6] == f'modkit-{c[1]}-{c[2]}-{c[8][:12]}.zip' and re.fullmatch(r'[1-9]\d{0,6}', c[7]) and int(c[7]) <= MOD_MAX_KIT:
            if any((r['title'], r['port'], r['version']) == (c[1], c[2], c[3]) for r in kits):
                raise Problem(f'{path}:{n}: {c[2]} {c[3]} has a row already')
            kits.append(dict(title=c[1], port=c[2], version=c[3], date=c[4], needs=int(c[5]), file=c[6], size=int(c[7]), sha256=c[8]))
        elif ok and c[0] in ('mod', 'match') and len(c) == 4 and c[3]:
            mods.append(tuple(c))
        elif ok and c[0] == 'note' and len(c) >= 6 and VERSION.fullmatch(c[3]) and re.fullmatch('[a-z]{1,16}', c[4]) and c[5]:
            notes.append(tuple(c[1:]))   # a later kind or column is kept as it is
        elif ok and re.fullmatch('[a-z]{1,16}', c[0]) and c[0] not in ('kit', 'mod', 'match', 'note'):
            later.append(line)   # a later kind of row, kept as it is
        else:
            raise Problem(f'{path}:{n}: not a kit, mod, match or note row')
    return kits, mods, notes + [(x,) for x in later]


# ----- the catalogue (BUILD-KITS.md, "The catalogue"): peanuts/catalog/<title ID>/<entry>.tsv into the list's entry rows

def https(u):
    """Whether u is an https link the app opens: a host, no spaces, no user part"""
    return bool(re.fullmatch(r'https://[a-z0-9.-]+\.[a-z]{2,}(/[^\s@]*)?', u))


def catalog_entry(repo, path):
    """An entry file's rows for the list, (entry, title ID, entry, field, value...); Problem with what is wrong"""
    path = Path(path)
    title, name = path.parent.name, path.stem
    where = f'{CATALOG}/{title}/{path.name}'
    if not ID.fullmatch(title) or not MOD_PORT.fullmatch(name):
        raise Problem(f'{where}: not {CATALOG}/<title ID>/<entry>.tsv with an entry of a-z, 0-9 and -')
    lines = path.read_bytes().decode('utf-8').replace('\r\n', '\n').split('\n')
    if lines[0] != CATALOG_HEAD:
        raise Problem(f'{where}: its first line is not "{CATALOG_HEAD.replace(chr(9), " ")}"')
    rows, seen = [], {}
    ports = {port for t, port, _ in mod_recipes(repo) if t == title}
    for n, line in enumerate(lines[1:], 2):
        if not line or line.startswith('#'):
            continue
        c = line.split('\t')
        f, v = c[0], c[1:]
        bad = lambda why: Problem(f'{where}:{n}: {why}')
        if not v or any(not x or x != x.strip() for x in v):
            raise bad('a field without a value, or with spaces around one')
        if any(g in x for x in v for g in ('\u00b7', '\u2013', '\u2014', '\u2022')):
            raise bad('no dashes or separator glyphs in words for players')
        if f in ('name', 'by') and len(v) == 1:
            pass
        elif f == 'site' and len(v) == 1 and https(v[0]):
            pass
        elif f == 'license' and len(v) == 1 and v[0] in LICENSES:
            pass
        elif f == 'kit' and len(v) == 1:
            if v[0] not in ports:
                raise bad(f'no mod port {v[0]} for {title} (dm/games/{title}/mod_ports/)')
        elif f == 'source' and v[0] == 'page' and len(v) == 2 and https(v[1]):
            pass
        elif f == 'status' and len(v) in (6, 7) and VERSION.fullmatch(v[0]) and VERSION.fullmatch(v[1]) and v[2] in STATES and re.fullmatch(r'\d{4}-\d{2}-\d{2}', v[3]):
            if v[2] == 'works' and v[4] == '-':
                raise bad('works needs the device it was played on')
        else:
            raise bad(f'not a field this format has, or not in its form: {f}')
        if f not in ('source', 'status') and f in seen:
            raise bad(f'{f} twice')
        seen[f] = v
        rows.append(('entry', title, name, f, *v))
    for f in ('name', 'by', 'license', 'source', 'status'):
        if f not in seen:
            raise Problem(f'{where}: no {f} row')
    if any(r[3] == 'status' and r[6] == 'port' for r in rows) and 'kit' not in seen:
        raise Problem(f'{where}: a status port needs the kit row that converts the mod')
    for r in rows:
        if not OLD_ROW.fullmatch('\t'.join(r)):
            raise Problem(f'{where}: a row an app of 0.1.10 or later would not read: {r}')
    return rows


def catalog_rows(repo, only=()):
    """Every entry of the tree, as the list's lines, by title ID and entry"""
    out = []
    for p in sorted((Path(repo) / CATALOG).glob('*/*.tsv')):
        if not only or p.parent.name in only:
            out += ['\t'.join(r) for r in catalog_entry(repo, p)]
    return out


# ----- mod kits: the commands

def mod_make(repo, only=()):
    """The tree's kits by file name, and its list"""
    out, kits, mods, notes = {}, [], [], []
    for title, port, p in mod_recipes(repo, only):
        if not ID.fullmatch(title) or not MOD_PORT.fullmatch(port):
            raise Problem(f'{p}: not dm/games/<title ID>/mod_ports/<port>.tsv with a port of a-z, 0-9 and -')
        recipe = p.read_bytes().replace(b'\r\n', b'\n')
        text = recipe.decode('utf-8')
        v, *older = mod_notes(repo, title, port)
        need = mod_level_of(repo, text)
        if v['needs'] < need:
            raise Problem(f'{MOD_NOTES}/{title}-{port}.tsv: {v["version"]} says port level {v["needs"]}, the recipe\'s rows need {need}')
        for c in mod_rows(text):
            for to in {'move': c[2:3], 'gamefile': c[2:3], 'text': c[1:2], 'texture': c[1:2]}.get(c[0], []):
                if mod_unsafe(to):
                    raise Problem(f'{p}: {to}: {mod_unsafe(to)}: a port writes into romfs/ only and never code')
        data = mod_zip(title, port, v['version'], v['needs'], recipe)
        if len(data) > MOD_MAX_KIT:
            raise Problem(f'{p}: the kit is larger than the app takes')
        name = f'modkit-{title}-{port}-{sha(data)[:12]}.zip'
        kits.append(dict(title=title, port=port, version=v['version'], date=v['date'], needs=v['needs'], file=name, size=len(data), sha256=sha(data)))
        out[name] = data
        mods += [({'name': 'mod'}.get(c[0], c[0]), title, port, c[1]) for c in sorted((c for c in mod_rows(text) if c[0] in ('name', 'match')), key=lambda c: c[0] != 'name')]
        notes += [(title, port, x['version'], *n) for x in (v, *older) for n in x['notes']]
    notes += [(line,) for line in catalog_rows(repo, only)]   # the catalogue's entry rows: a kind an earlier app passes over
    return out, mod_list_text(kits, mods, notes)


def mod_build(repo, d, only=(), list_only=False):
    """The kits and the list into d; list_only: the list alone, what a remote APK carries (it gets a kit when a mod is added)"""
    out, text = mod_make(repo, only)
    d = Path(d)
    d.mkdir(parents=True, exist_ok=True)
    for f in d.glob('modkit-*.zip'):
        f.unlink()
    for name, data in {} if list_only else out.items():
        (d / name).write_bytes(data)
    (d / MOD_LIST).write_bytes(text.encode())
    return out


def mod_verify(repo, d):
    """What is wrong with the kits and the list in d"""
    out, text = mod_make(repo)
    d, problems = Path(d), []
    mod_read_list(d / MOD_LIST)
    if (d / MOD_LIST).read_bytes() != text.encode():
        problems.append(f'{MOD_LIST} is not what this tree makes')
    for name, data in out.items():
        f = d / name
        if not f.is_file():
            problems.append(f'{name}: missing')
        elif f.read_bytes() != data:
            problems.append(f'{name}: not the bytes this tree makes')
    return problems + [f'{f.name}: no row names it' for f in sorted(d.glob('modkit-*.zip')) if f.name not in out]


def mod_merge(published, new):
    """The published list with the new one's versions, mods and notes. A published version whose recipe changed is refused: a change is a new version. A port is
    published from 1.0.0 on: an earlier version (what a branch carries until its 1.0.0 is ready) stays out, and a port that has no other with it"""
    kits, mods, notes = mod_read_list(new)
    kits = [r for r in kits if version_key(r['version']) >= (1, 0, 0)]
    ports = {(r['title'], r['port']) for r in kits}
    later = [n for n in notes if len(n) == 1]   # later kinds of rows as the tree has them: its catalogue is the one published, entries taken out go
    mods, notes = [r for r in mods if r[1:3] in ports], [n for n in notes if len(n) > 1 and n[:2] in ports and version_key(n[2]) >= (1, 0, 0)] + later
    if not published:
        return mod_list_text(kits, mods, notes)
    old, old_mods, old_notes = mod_read_list(published)
    have = {(r['title'], r['port'], r['version']): r for r in kits}
    for r in old:
        k = (r['title'], r['port'], r['version'])
        if k in have and have[k]['sha256'] != r['sha256']:
            raise Problem(f'{r["port"]} {r["version"]} is published and its recipe changed: a change is a new version ({MOD_NOTES}/{r["title"]}-{r["port"]}.tsv)')
        if k not in have:
            kits.append(r)
    mods += [r for r in old_mods if not any(x[1:3] == r[1:3] for x in mods)]
    notes += [n for n in old_notes if len(n) == 1 and not n[0].startswith('entry\t') and n not in notes or len(n) > 1 and not any(x[:3] == n[:3] for x in notes)]
    return mod_list_text(kits, mods, notes)


def mod_install(d, serial):
    """The list and the kits of d into the test app's cache, as ModKits leaves them"""
    d = Path(d)
    kits = mod_read_list(d / MOD_LIST)[0]
    adb(serial, 'shell', 'run-as', TEST_APP, 'mkdir', '-p', 'files/peanuts/kits/mods')
    for src, name in [(d / r['file'], 'mods/' + r['sha256'] + '.zip') for r in kits if (d / r['file']).is_file()] + [(d / MOD_LIST, MOD_LIST)]:
        tmp = '/data/local/tmp/pn-' + name.replace('/', '-')
        adb(serial, 'push', str(src), tmp)
        try:
            adb(serial, 'shell', 'run-as', TEST_APP, 'cp', tmp, f'files/peanuts/kits/{name}')
        finally:
            adb(serial, 'shell', 'rm', '-f', tmp)
    return f'{len(kits)} mod kits and {MOD_LIST} in {TEST_APP} on {serial}'


def mods(repo, a):
    """kits.py mods <command>"""
    d = Path(getattr(a, 'dir', None) or repo / MOD_DIR)
    if a.mods == 'build':
        print(f'mod kits: {len(mod_build(repo, d, a.only, a.list_only))} in {d}')
    elif a.mods == 'verify':
        problems = mod_verify(repo, d)
        for x in problems:
            print(x, file=sys.stderr)
        if problems:
            raise Problem(f'{len(problems)} problems in {d}')
        print(f'verify: {len(list(d.glob("modkit-*.zip")))} mod kits and {MOD_LIST} are right')
    elif a.mods == 'merge':
        sys.stdout.write(mod_merge(None if a.published == '-' else a.published, a.new))
    else:
        print(mod_install(d, a.serial))


# ----- the release a line's kits are on

def release_tag(version):
    """The kits release of an app version's line, as Kits.tag: kits for 0.1.x (and a version that is not X.Y...), kits-<major>.<minor> from 0.2.0 on"""
    m = re.match(r'(\d{1,6})\.(\d{1,6})(?!\d)', version or '')   # Kits.tag's pattern: an overlong number is no line
    if not m:
        return 'kits'
    major, minor = int(m.group(1)), int(m.group(2))
    return 'kits' if major == 0 and minor <= 1 else f'kits-{major}.{minor}'


# ----- the command line

def main(argv=None):
    ap = argparse.ArgumentParser(prog='kits.py', description=__doc__.split('\n\n')[0], epilog='Developed by @davdxpx.')
    sub = ap.add_subparsers(dest='cmd', required=True)
    only = dict(action='append', default=[], metavar='TITLE_ID')
    p = sub.add_parser('build'); p.add_argument('--only', **only); p.add_argument('--add', **only); p.add_argument('--version')
    p.add_argument('--unsigned', action='store_true'); p.add_argument('--source', default=UNSIGNED_SOURCE)
    p = sub.add_parser('verify'); p.add_argument('dir', nargs='?'); p.add_argument('--complete', action='store_true'); p.add_argument('--only', **only)
    p.add_argument('--twice', action='store_true'); p.add_argument('--version'); p.add_argument('--allow-dev-seeds', action='store_true')
    p = sub.add_parser('equivalence'); p.add_argument('--only', **only)
    p = sub.add_parser('diff'); p.add_argument('old'); p.add_argument('new'); p.add_argument('--kits', action='append', default=[])
    p = sub.add_parser('install'); p.add_argument('dir', nargs='?'); p.add_argument('--serial', required=True); p.add_argument('--only', **only)
    p.add_argument('--app', default=TEST_APP); p.add_argument('--unsigned', action='store_true')
    p = sub.add_parser('next'); p.add_argument('dir', nargs='?'); p.add_argument('--only', **only); p.add_argument('--date')
    p = sub.add_parser('stamp'); p.add_argument('dir', nargs='?'); p.add_argument('--only', **only); p.add_argument('--again', action='store_true')
    p = sub.add_parser('history'); p.add_argument('file', nargs='?')
    p = sub.add_parser('published'); p.add_argument('new'); p.add_argument('old', nargs='*'); p.add_argument('--history')
    p = sub.add_parser('merge'); p.add_argument('published'); p.add_argument('new'); p.add_argument('--only', action='append', required=True)
    m = sub.add_parser('mods').add_subparsers(dest='mods', required=True)
    p = m.add_parser('build'); p.add_argument('dir', nargs='?'); p.add_argument('--only', **only); p.add_argument('--list-only', action='store_true')
    p = m.add_parser('verify'); p.add_argument('dir', nargs='?')
    p = m.add_parser('merge'); p.add_argument('published'); p.add_argument('new')
    p = m.add_parser('install'); p.add_argument('dir', nargs='?'); p.add_argument('--serial', required=True)
    p = sub.add_parser('tag'); p.add_argument('version', nargs='?')
    p = sub.add_parser('min-app'); p.add_argument('version'); p.add_argument('dir')
    p = sub.add_parser('keygen'); p.add_argument('private')
    p = sub.add_parser('sign'); p.add_argument('private'); p.add_argument('files', nargs='+')
    a = ap.parse_args(argv)
    sys.stdout.reconfigure(newline='\n', encoding='utf-8')   # release-kits.sh reads the output (a manifest, kit names): no CR LF on Windows
    repo = REPO
    for g in (getattr(a, 'only', None) or []) + (getattr(a, 'add', None) or []):
        if not ID.fullmatch(g):
            ap.error(f'not a title ID: {g}')
    d = Path(getattr(a, 'dir', None) or repo / DIR)
    try:
        if a.cmd in ('build', 'verify') and a.only and (bad := added_problems(repo, [g for g in a.only if g not in release_games(repo)])):
            raise Problem('not a release game (android/app/gradle.properties nxGames), and a build kit cannot add it: ' + '; '.join(bad))
        if a.cmd == 'build' and a.unsigned:
            games = list(dict.fromkeys(a.only + a.add))
            if not games:
                raise Problem('build --unsigned makes the kits of the games named with --only or --add, one at least')
            if bad := added_problems(repo, games):
                raise Problem('an unsigned kit is data only: ' + '; '.join(bad))
            build(repo, games, a.version or version_of(repo))
            for p in make_unsigned(repo, d, games, source=a.source):
                print(f'unsigned kit: {p.relative_to(repo).as_posix() if p.is_relative_to(repo) else p} (SHA-256 {sha(p.read_bytes())})')
        elif a.cmd == 'build':
            build(repo, list(dict.fromkeys((a.only or release_games(repo)) + a.add)), a.version or version_of(repo))
        elif a.cmd == 'verify':
            problems = twice(repo, a.only or release_games(repo), a.version or version_of(repo)) if a.twice else []
            problems += verify(repo, d, a.complete, a.only, a.allow_dev_seeds)
            for x in problems:
                print(x, file=sys.stderr)
            if problems:
                raise Problem(f'{len(problems)} problems in {d}')
            m = one_manifest(d)
            kits = list(d.glob('kit-*.zip'))
            print(f'verify: {len(kits)} kits ({sum(k.stat().st_size for k in kits) / 1048576:.1f} MB) and {m.name} are right' + (', and the same on a second run' if a.twice else ''))
        elif a.cmd == 'equivalence':
            games = a.only or release_games(repo)
            problems = equivalence(repo, games)
            for x in problems:
                print(x, file=sys.stderr)
            if problems:
                raise Problem(f'{len(problems)} differences')
            print(f'equivalence: for all {len(games)} games a remote tools.zip with the kit placed holds what a bundled one does')
        elif a.cmd == 'diff':
            print('\n'.join(diff(repo, a.old, a.new, a.kits)))
        elif a.cmd == 'install' and a.unsigned:
            print(install_unsigned(repo, a.serial, a.only))
        elif a.cmd == 'install':
            print(install(repo, d, a.serial, a.only, a.app))
        elif a.cmd == 'next':
            print('\n'.join(next_versions(repo, d, a.only or release_games(repo), a.date)) or 'no game changed since its newest version')
        elif a.cmd == 'stamp':
            n, left = stamp(repo, d, a.only, a.again)
            for x in left:
                print(x, file=sys.stderr)
            print(f'{n} digests in {GAME_NOTES}')
            if left:
                raise Problem(f'{len(left)} games without')
        elif a.cmd == 'tag':
            print(release_tag(a.version or version_of(repo)))
        elif a.cmd == 'min-app':
            print('\n'.join(min_apps(repo, a.dir, a.version)))
        elif a.cmd == 'history':
            (Path(a.file).write_text(history_text(repo), encoding='utf-8', newline='\n') if a.file else sys.stdout.write(history_text(repo)))
        elif a.cmd == 'published':
            problems = published(a.new, a.old, a.history, repo)
            for x in problems:
                print(x, file=sys.stderr)
            if problems:
                raise Problem(f'{len(problems)} published versions changed')
        elif a.cmd == 'merge':
            sys.stdout.write(merge(None if a.published == '-' else a.published, a.new, a.only))
        elif a.cmd == 'mods':
            mods(repo, a)
        elif a.cmd == 'keygen':
            print(f'kits.py: the public key is in {keygen(repo, a.private)}: commit it. Keep {a.private} with whoever publishes the kits, never in git.')
        elif a.cmd == 'sign':
            print(f'signed {sign(repo, a.private, a.files)} files')
    except Problem as e:
        print(f'kits.py: {e}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
