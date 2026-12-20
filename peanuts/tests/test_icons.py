"""The Peanuts icons (android/app/src/peanuts/res/drawable/pi_*.xml) are what peanuts/scripts/icons.py writes: every file, byte for byte, and no
pi_*.xml without its icon there. The files said they came from an icons.py that was not in the repository (igawa6's note on #315); the script is
now the one source, so a new icon or a changed one goes through it."""
import contextlib
import importlib.util
import io
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / 'peanuts/scripts/icons.py'
DRAWABLE = REPO / 'android/app/src/peanuts/res/drawable'


def load():
    spec = importlib.util.spec_from_file_location('peanuts_icons', SCRIPT)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


JAVA = REPO / 'android/app/src/main/java'
NAME = re.compile(r'"([a-z][a-z0-9-]*)"')
# (call, the file it is in or None for any, which argument names the icon; -1: every other one from the fourth, GameAreas.group's label and icon pairs)
CALLS = [('Icons.get', None, 1), ('Icons.tile', None, 1), ('TouchPage.row', None, 1), ('row', 'TouchPage.java', 0), ('toggle', 'TouchPage.java', 0),
         ('slider', 'TouchPage.java', 0), ('fact', 'ModCatalogUi.java', 2),
         ('new FolderKind', None, 3), ('new Area', 'GameAreas.java', 2), ('group', 'GameAreas.java', -1), ('icon', 'CoverMarks.java', 1),
         ('round', 'CoverMarks.java', 4), ('icon', 'ModsSection.java', 1), ('rowLook', 'CheatsPage.java', 1)]


def args(text, start):
    """The top-level arguments of the call whose '(' is at start (strings and nested calls kept whole)"""
    out, depth, cur, i, quote = [], 0, '', start + 1, False
    while i < len(text):
        ch = text[i]
        if quote:
            cur += ch
            if ch == '\\':
                cur += text[i + 1]; i += 1
            elif ch == '"':
                quote = False
        elif ch == '"':
            quote, cur = True, cur + ch
        elif ch in '([{':
            depth, cur = depth + 1, cur + ch
        elif ch in ')]}':
            if depth == 0:
                return out + [cur.strip()]
            depth, cur = depth - 1, cur + ch
        elif ch == ',' and depth == 0:
            out, cur = out + [cur.strip()], ''
        else:
            cur += ch
        i += 1
    return out


def code_icon_names():
    """Every icon name the Java code passes by its literal in CALLS -> the files and lines that pass it"""
    found = {}
    for f in sorted(JAVA.rglob('*.java')):
        text = f.read_text(encoding='utf-8')
        for call, only, at in CALLS:
            if only and f.name != only:
                continue
            for m in re.finditer(r'(?<![\w.])' + re.escape(call) + r'\(', text):
                a = args(text, m.end() - 1)
                picked = a[3::2] if at == -1 else a[at:at + 1]
                for arg in picked:
                    if arg.startswith('"') and not arg.endswith('"'):
                        continue
                    for n in NAME.findall(arg):
                        found.setdefault(n, set()).add(f'{f.name}:{text.count(chr(10), 0, m.start()) + 1}')
    return found


class Icons(unittest.TestCase):
    def test_files_are_what_the_script_writes(self):
        r = subprocess.run([sys.executable, str(SCRIPT), '--check'], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def test_each_file_names_its_source(self):
        files = sorted(DRAWABLE.glob('pi_*.xml'))
        self.assertGreater(len(files), 30)
        for f in files:
            self.assertIn('written by peanuts/scripts/icons.py', f.read_text(encoding='utf-8').splitlines()[1], f.name)

    def test_check_finds_a_hand_edit_and_a_stray_file(self):
        m = load()
        with tempfile.TemporaryDirectory(prefix='icons_') as t:
            out = Path(t)
            for f in DRAWABLE.glob('pi_*.xml'):
                shutil.copy(f, out / f.name)
            m.OUT = out
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(m.main(['icons.py', '--check']), 0)
            (out / 'pi_key.xml').write_text((out / 'pi_key.xml').read_text(encoding='utf-8').replace('1.75', '2'), encoding='utf-8')
            (out / 'pi_stray.xml').write_text('<vector/>', encoding='utf-8')
            said = io.StringIO()
            with contextlib.redirect_stdout(said):
                self.assertEqual(m.main(['icons.py', '--check']), 1)
            self.assertIn('pi_key.xml', said.getvalue())
            self.assertIn('pi_stray.xml', said.getvalue())
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(m.main(['icons.py']), 0)   # written again: the key as before, the stray file gone
                self.assertEqual(m.main(['icons.py', '--check']), 0)
            self.assertFalse((out / 'pi_stray.xml').exists())
            self.assertEqual((out / 'pi_key.xml').read_bytes(), (DRAWABLE / 'pi_key.xml').read_bytes())

    def test_every_name_the_code_asks_for_is_drawn(self):
        # Icons.get returns null for a name with no pi_<name>.xml: the row keeps its emoji, a button stays empty. Settings' tables are checked in
        # test_settings_sections, Home's views in test_home_views; these are the other calls that take an icon by name
        names = code_icon_names()
        for known in ('saves', 'folder-saves', 'frame-gen', 'share', 'download', 'touch-controls', 'key', 'kit', 'eye-off', 'view-covers', 'motion'):
            self.assertIn(known, names, 'the scan below lost a call it should read')
        drawn = {f.stem[3:] for f in DRAWABLE.glob('pi_*.xml')}
        missing = sorted(f'{n} ({", ".join(sorted(names[n])[:2])})' for n in names if n.replace('-', '_') not in drawn)
        self.assertEqual(missing, [], 'icons asked for by name with no drawing: add them to peanuts/scripts/icons.py')

    def test_layers_follow_the_rules(self):
        m = load()
        for name, layers in m.ICONS.items():
            self.assertRegex(name, r'^[a-z][a-z_]*$', 'a resource name: pi_' + name)
            kinds = [k for k, _ in layers]
            self.assertTrue(set(kinds) <= {'s', 'k', 'f'}, name)
            self.assertIn('s', kinds, name + ': every icon has a shell')
            for _, d in layers:
                self.assertRegex(d, r'^M', name + ': path data starts with a move')
                self.assertNotIn('"', d, name)


if __name__ == '__main__':
    unittest.main()
