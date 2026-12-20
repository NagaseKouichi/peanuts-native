"""Which launcher badge a build takes. build.gradle adds src/variant-test/res (a "T" dot at the icon's lower right) to main's res in every build,
the Peanuts app (-PnxApp=peanuts) too, and src/peanuts/res to the Peanuts app's release and debug build types, whose res
overrides main's by name. The overlay's empty ic_launcher_badge*.xml therefore win: Peanuts Native shows the clean peanut, while the test app built
without -PnxApp keeps its T."""
import re
import unittest
import xml.etree.ElementTree as ET
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
APP = REPO / 'android/app'
OVERLAY = 'src/peanuts/res'
ANDROID = '{http://schemas.android.com/apk/res/android}'


def variant_dir():
    """The res dir build.gradle adds to main in every build: the test app's badge."""
    m = re.search(r"res\.srcDirs \+= '(src/variant-[^']+)'", (APP / 'build.gradle').read_text(encoding='utf-8'))
    assert m, "build.gradle's variant res line changed: check which badge the Peanuts app takes now"
    return m.group(1)


def take(name, dirs):
    """The drawable a build takes: the first of dirs (highest priority first) that has it."""
    for d in dirs:
        f = APP / d / 'drawable' / f'{name}.xml'
        if f.is_file():
            return f
    raise AssertionError(f'{name} is in none of {dirs}')


def drawn(f):
    """The colours a vector paints with that are not fully transparent (#00RRGGBB, #0RGB)."""
    colours = (p.get(ANDROID + k) for p in ET.parse(f).getroot().iter('path') for k in ('fillColor', 'strokeColor'))
    return [c for c in colours if c and not re.fullmatch(r'#(00[0-9A-Fa-f]{6}|0[0-9A-Fa-f]{3})', c)]


def badges(dirs):
    """The badge drawables the build's launcher layers (foreground, themed monochrome) put over the peanut or banana."""
    return sorted({n for layers in ('ic_launcher_foreground', 'ic_launcher_monochrome')
                   for n in re.findall(r'@drawable/(ic_launcher_badge\w*)', take(layers, dirs).read_text(encoding='utf-8'))})


class LauncherBadge(unittest.TestCase):
    def test_peanuts_app_is_built_with_the_overlay(self):
        line = next((l for l in (APP / 'build.gradle').read_text(encoding='utf-8').splitlines() if "if (nxApp == 'peanuts') { release { res.srcDirs" in l), '')
        self.assertIn(f"release {{ res.srcDirs += '{OVERLAY}' }}", line)
        self.assertIn(f"debug {{ res.srcDirs += '{OVERLAY}' }}", line)

    def test_peanuts_app_shows_no_badge(self):
        dirs = [OVERLAY, 'src/main/res', variant_dir()]   # build type over main
        names = badges(dirs)
        self.assertEqual(names, ['ic_launcher_badge', 'ic_launcher_badge_mono'])
        for n in names:
            f = take(n, dirs)
            self.assertEqual(f.parent.parent, APP / OVERLAY, f'{n} comes from {f}, not the Peanuts overlay')
            self.assertEqual(drawn(f), [], f'{n} draws something')

    def test_test_app_keeps_its_t(self):
        dirs = ['src/main/res', variant_dir()]
        for n in badges(dirs):
            self.assertTrue(drawn(take(n, dirs)), f'{n} of the test app draws nothing')


if __name__ == '__main__':
    unittest.main()
