"""Use the Peanuts importer for Windows game packages and shared fonts."""

import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

ARCHIVE_SUFFIXES = frozenset(('.xci', '.nsp', '.nsz', '.xcz'))


def resolve_importer(config, host=None):
    if config.get('importer'):
        path = Path(config['importer']).resolve()
        if path.is_file():
            return path
        raise ValueError('The selected Peanuts importer executable does not exist.')
    if host:
        sibling = Path(host).resolve().with_name('nximport_cli.exe')
        if sibling.is_file():
            return sibling
    tool = shutil.which('nximport_cli')
    if tool:
        return Path(tool).resolve()
    raise ValueError('Build the Peanuts importer and select nximport_cli in Settings, or put it beside the Windows host.')


def run_importer(config, host, command, *paths, capture=False):
    keys = config.get('keys')
    if not keys or not Path(keys).is_file():
        raise ValueError('Select your console keys file in Settings.')
    env = dict(os.environ, NX_KEYS=str(Path(keys).resolve()))
    args = [str(resolve_importer(config, host)), command, *map(str, paths)]
    options = dict(env=env, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0),
                   encoding='utf-8', errors='replace')
    if capture:
        result = subprocess.run(args, capture_output=True, **options)
        if result.returncode:
            raise ValueError(result.stderr.strip() or f'Peanuts importer {command} exited with code {result.returncode}.')
        return result.stdout
    with subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, **options) as process:
        for line in process.stdout:
            if line.strip():
                print(line.rstrip(), flush=True)
        code = process.wait()
    if code:
        raise ValueError(f'Peanuts importer {command} exited with code {code}. See Activity.')


def archive_info(paths, config, host=None):
    if not paths or any(p.suffix.lower() not in ARCHIVE_SUFFIXES or not p.is_file() for p in paths):
        raise ValueError('Select XCI, NSP, NSZ or XCZ game files.')
    rows = run_importer(config, host, 'probe-tsv', *paths, capture=True)
    titles = []
    for line in rows.splitlines():
        fields = re.fullmatch(r'([0-9a-fA-F]{16})\t([0-9a-fA-F]{16})\t([012])\t([0-9]+)', line)
        if not fields:
            raise ValueError('The selected Peanuts importer returned invalid title metadata.')
        title, base, kind, version = fields.groups()
        titles.append((title.upper(), base.upper(), int(kind), int(version)))
    bases = {title for title, _, kind, _ in titles if kind == 0}
    if len(bases) != 1:
        raise ValueError('Select files for one base game, optionally with its updates and add-ons.')
    base = bases.pop()
    if any(app != base for _, app, _, _ in titles):
        raise ValueError('The selection includes an update or add-on for another game.')
    return (base, sorted({version for _, _, kind, version in titles if kind == 1 and version}),
            len({title for title, _, kind, _ in titles if kind == 2}))


def file_identity(path):
    stat = path.stat()
    return [str(path.resolve()), stat.st_size, stat.st_mtime_ns]


def fingerprint(value):
    return hashlib.sha256(json.dumps(value, ensure_ascii=True).encode('ascii')).hexdigest()


def package_archives(paths, identities, title, work, config, host, validate):
    folder = work / 'windows-imports'
    output = folder / f'{title}-{fingerprint(identities)}.nup'
    if output.is_file():
        validate(output)
        return output
    folder.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='.i-', dir=folder) as temp:
        staged = Path(temp) / 'game.nup'
        print('Importing game archives into a NUP package', flush=True)
        run_importer(config, host, 'nup', '--keep-base', staged, title, *paths)
        validate(staged)
        if [file_identity(p) for p in paths] != identities:
            raise ValueError('A game archive changed while it was being imported.')
        staged.replace(output)
    return output


def firmware_fonts(config, work, host=None):
    if not config.get('firmware'):
        return None
    source = Path(config['firmware']).resolve()
    if source.is_dir():
        sources = sorted(p for p in source.rglob('*') if p.is_file() and p.suffix.lower() == '.nca')
        if not sources:
            raise ValueError('The firmware folder contains no NCA files.')
    elif source.is_file() and source.suffix.lower() == '.zip':
        sources = [source]
    else:
        raise ValueError('Select a Switch firmware ZIP or a folder of firmware NCAs in Settings.')
    identity = [file_identity(p) for p in sources]
    folder = work / 'windows-firmware'
    output = folder / fingerprint([str(source), identity])

    def has_fonts(root):
        return all((root / 'fonts' / name).is_file() for name in ('standard.ttf', 'nintendo_ext.ttf'))

    if not has_fonts(output):
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='.firmware-', dir=folder) as temp:
            staged = Path(temp) / 'firmware'
            staged.mkdir()
            print('Extracting shared fonts from the selected firmware', flush=True)
            run_importer(config, host, 'fonts', source, staged / 'fonts')
            if not has_fonts(staged) or [file_identity(p) for p in sources] != identity:
                raise ValueError('The firmware did not produce a complete font set or changed during extraction.')
            try:
                staged.rename(output)
            except FileExistsError:
                if not has_fonts(output):
                    raise
    return output / 'fonts'
