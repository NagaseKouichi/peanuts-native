"""The presented-frame count that DM_KEYS `f<frame>` steps, DM_REC and DM_DETCLOCK follow (hle_os.c dm_guest_frame) advances once per game frame.

An NVN game's present goes through hle_nvn.c (dump_frame, which also numbers the log's `[nvn] frame <n>` lines) and, on Android, through
vka_present.c's present thread as well. Both called dm_guest_frame_tick, so on a phone the count ran at twice the `[nvn] frame` count
(GitHub issue #2462) while a smoke route's `reach` row reads the `[nvn]` one. A guest Vulkan game (vka_guest.c) has no NVN present and counts
its own. Read from the sources, without a build."""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[3]
CALL = re.compile(r'(?<![\w.])dm_guest_frame_tick\s*\(\s*\)\s*;')   # a call: the declaration and the definitions have `void` in their parentheses


def strip_comments(text):
    text = re.sub(r'/\*.*?\*/', lambda m: '\n' * m.group(0).count('\n'), text, flags=re.S)
    return re.sub(r'//[^\n]*', '', text)


def callers():
    out = {}
    for p in sorted((ROOT / 'dm').rglob('*')):
        if p.suffix not in ('.c', '.m', '.mm', '.cpp', '.h', '.inc') or 'tests' in p.relative_to(ROOT).parts: continue
        n = len(CALL.findall(strip_comments(p.read_text(errors='replace'))))
        if n: out[p.relative_to(ROOT).as_posix()] = n
    return out


class GuestFrameCount(unittest.TestCase):
    def test_one_tick_per_present_path(self):
        self.assertEqual(callers(), {'dm/gfx/nvn/hle_nvn.c': 1, 'dm/gfx/vk_android/vka_guest.c': 1})

    def test_nvn_tick_beside_the_nvn_frame_count(self):   # the count DM_KEYS reads and the `[nvn] frame` lines move together
        body = strip_comments((ROOT / 'dm/gfx/nvn/hle_nvn.c').read_text())
        start = body.index('static void dump_frame(void)')
        end = body.index('\n}\n', start)
        fn = body[start:end]
        self.assertIn('g_frame++', fn)
        self.assertRegex(fn, CALL)

    def test_android_present_thread_does_not_count(self):
        body = strip_comments((ROOT / 'dm/gfx/vk_android/vka_present.c').read_text())
        self.assertNotRegex(body, CALL)


if __name__ == '__main__':
    unittest.main()
