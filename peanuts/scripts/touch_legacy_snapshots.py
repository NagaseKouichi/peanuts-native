"""Writes android/app/src/jvmtest/touch-legacy-layout.txt: where the on-screen controls' layout before per-control placement (TouchControls.layout(),
groups() and their clamp at dev 8f11b3190) put each control, for screens of several shapes, with and without groups the player moved. The methods are
taken from that commit's TouchControls.java as they are, wrapped in a class without Android and run on the JVM. LegacyLayoutJvmTest checks
dev.peanuts.touch.LegacyLayout against these numbers (within a pixel).

    python peanuts/scripts/touch_legacy_snapshots.py [--rev 8f11b3190]

Needs git (the commit) and a JDK (javac, java) on PATH."""
import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC = 'android/app/src/main/java/dev/nxnative/android/TouchControls.java'
OUT = ROOT / 'android/app/src/jvmtest/touch-legacy-layout.txt'
IDS = ['zl', 'l', 'zr', 'r', 'minus', 'plus', 'stick_l', 'dpad', 'l3', 'a', 'b', 'x', 'y', 'stick_r', 'r3']

NONE = [(0, 0, 1)] * 6
MOVED = [(12.5, -30, 1.3), (0, 0, 1), (-40, 10, 0.8), (5, 5, 2.0), (300, 0, 1), (-1000, -1000, 1.5)]
SMALL = [(0, -20, 0.5), (30, 0, 0.7), (-25, -60, 1.1), (0, 0, 1), (0, 40, 1.9), (10, 10, 0.5)]


def pic_x(w, h, size=100):
    """PictureFit.rect's x for a fitted 16:9 picture centred in a w x h view, at size % (float32 as Java has it)"""
    import struct
    f = lambda v: struct.unpack('f', struct.pack('f', v))[0]
    pw = f(f(h * f(16 / 9)) / w) if w > f(h * f(16 / 9)) else 1.0
    pw = f(pw * f(size / 100))
    return f(f(1 - pw) * 0.5)


# name, w, h, unit (px per 1/135 inch), overall size, picture x
SCREENS = [
    ('phone-landscape', 2400, 1080, 3.0, 1.0, pic_x(2400, 1080)),
    ('phone-portrait', 1080, 2400, 3.0, 1.0, 0.0),
    ('tablet-4x3', 2048, 1536, 1.9555556, 1.0, pic_x(2048, 1536)),
    ('fold-outer', 2316, 904, 2.8666666, 1.0, pic_x(2316, 904)),      # 315 units high: fit 0.93
    ('fold-inner', 2176, 1812, 2.762963, 1.0, pic_x(2176, 1812)),
    ('short', 1920, 720, 3.0, 1.0, pic_x(1920, 720)),                # 240 units high: fit 0.71
    ('thor-top', 1920, 1080, 2.7185185, 1.0, pic_x(1920, 1080)),
    ('ultrawide', 2960, 1080, 3.0, 0.6, pic_x(2960, 1080)),           # side bars wider than the stick: centred in them
    ('picture-70', 2400, 1080, 3.0, 1.5, pic_x(2400, 1080, 70)),
]
CASES = [(f'{s[0]}/{g}', *s[1:], groups) for s in SCREENS for g, groups in (('none', NONE), ('moved', MOVED), ('small', SMALL))]


def method(t, head):
    i = t.index(head)
    j = t.index('\n    }', i)
    return t[i:j + 6]


def harness(src):
    consts = src[src.index('    private static final long A = 1'):src.index(';', src.index('    private static final long A = 1')) + 1]
    body = src[src.index('        float fit = Math.min(1f, h / u / 340f)'):src.index('        groups(w, h, u);') + len('        groups(w, h, u);')]
    return '\n'.join([
        'public final class OldLayout {',
        '    static final class RectF { RectF(float a, float b, float c, float d) {} }',
        consts,
        '    private static final int BUTTON = 0, STICK = 1, DPAD = 2, MAX = 24;',
        '    private static final int SHAPE_ROUND = 0, SHAPE_SHOULDER = 1;',
        '    private static final int GROUPS = 6;',
        '    private int n;',
        '    private final int[] kind = new int[MAX], stick = new int[MAX], shape = new int[MAX];',
        '    private final long[] buttons = new long[MAX];',
        '    private final float[] cx = new float[MAX], cy = new float[MAX], r = new float[MAX];',
        '    private final String[] label = new String[MAX];',
        '    private final float[] gdx = new float[GROUPS], gdy = new float[GROUPS], gsc = new float[GROUPS];',
        '    private final RectF[] gbox = new RectF[GROUPS];',
        '    private float picX, scale;',
        method(src, '    private int add('),
        method(src, '    private int groupOf('),
        method(src, '    private void groups('),
        '    @SuppressWarnings("unused") void run(int w, int h, float u) {',
        body,
        '    }',
        '    public static void main(String[] a) {',
        '        OldLayout o = new OldLayout();',
        '        int w = Integer.parseInt(a[0]), h = Integer.parseInt(a[1]);',
        '        float u = Float.parseFloat(a[2]);',
        '        o.scale = Float.parseFloat(a[3]); o.picX = Float.parseFloat(a[4]);',
        '        for (int g = 0; g < GROUPS; g++) { o.gdx[g] = Float.parseFloat(a[5 + 3 * g]); o.gdy[g] = Float.parseFloat(a[6 + 3 * g]); o.gsc[g] = Float.parseFloat(a[7 + 3 * g]); }',
        '        o.run(w, h, u);',
        '        for (int i = 0; i < o.n; i++) System.out.println(o.cx[i] + " " + o.cy[i] + " " + o.r[i]);',
        '    }',
        '}',
        ''])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--rev', default='8f11b3190')
    rev = ap.parse_args().rev
    src = subprocess.run(['git', '-C', str(ROOT), 'show', f'{rev}:{SRC}'], capture_output=True, text=True, encoding='utf-8', check=True).stdout
    with tempfile.TemporaryDirectory() as d:
        (Path(d) / 'OldLayout.java').write_text(harness(src), encoding='utf-8')
        subprocess.run(['javac', '-encoding', 'UTF-8', '-d', d, str(Path(d) / 'OldLayout.java')], check=True)
        lines = [f'# TouchControls.layout() at {rev}, run by peanuts/scripts/touch_legacy_snapshots.py: "case <name> <w> <h> <unit> <size> <picture x> '
                 '<six groups: dx dy scale>", then each control "<id> <centre x> <centre y> <radius>" in pixels']
        for name, w, h, u, scale, px, groups in CASES:
            args = [str(w), str(h), repr(u), repr(scale), repr(px)] + [repr(float(v)) for g in groups for v in g]
            out = subprocess.run(['java', '-cp', d, 'OldLayout', *args], capture_output=True, text=True, check=True).stdout.split('\n')
            rows = [r for r in out if r.strip()]
            if len(rows) != len(IDS):
                sys.exit(f'{name}: {len(rows)} controls')
            lines.append('case ' + name + ' ' + ' '.join(args))
            lines += [f'{i} {r.strip()}' for i, r in zip(IDS, rows)]
    OUT.write_text('\n'.join(lines) + '\n', encoding='utf-8', newline='\n')
    print(f'{OUT.relative_to(ROOT)}: {len(CASES)} cases')


if __name__ == '__main__':
    main()
