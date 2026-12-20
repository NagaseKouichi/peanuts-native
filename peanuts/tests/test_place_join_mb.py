"""DM_VK_PLACE_JOIN_MB (dm/gfx/vk_android/vka_mem.c join_cap): the largest run of a memory pool's placed parts the Android replay joins into one. Without the switch the cap
is measured: half of what MemAvailable holds past the texture cache's reserve when the join is decided, 256 to 2048 MiB, and 256 MiB while memory is under pressure
(vka_place.h vkp_join_cap_auto, vka_tex.c vka_tex_join_mem). The player's own DM_VK_PLACE_JOIN_MB line (env.txt, Extra environment: the process environment the switch
reads) fixes it. The profile has no key for it (NieR:Automata's two profiles set 512 until the cap was measured: GitHub issues #394, #651).

Checked here: the cap rule (vka_place.h vkp_join_mode / vkp_join_cap_auto) compiled and run."""
from pathlib import Path
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
MEM = ROOT / 'dm/gfx/vk_android/vka_mem.c'


PLACE = ROOT / 'dm/gfx/vk_android/vka_place.h'
PROG = r'''
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {   // argv: env set (0/1), env value, MemAvailable MiB, texture cache reserve MiB, pressed (0/1) -> the cap in MiB (0 = joins off)
    (void)argc; int set = atoi(argv[1]); double env = atof(argv[2]); unsigned long long avail = strtoull(argv[3], NULL, 10) << 20;
    unsigned long long reserve = strtoull(argv[4], NULL, 10) << 20; int pressed = atoi(argv[5]);
    long long m = vkp_join_mode(set, env);
    printf("%llu\n", m < 0 ? (unsigned long long)(vkp_join_cap_auto(avail, reserve, pressed) >> 20) : (unsigned long long)m); return 0;
}
'''


@unittest.skipUnless(shutil.which('cc'), 'needs a C compiler')
class JoinCap(unittest.TestCase):   # vka_place.h, as vka_mem.c join_cap uses it: measured from MemAvailable past the texture cache's reserve unless the player's line fixes it
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        c = Path(cls.tmp.name, 'j.c'); c.write_text(f'#include "{PLACE}"\n' + PROG)
        cls.bin = Path(cls.tmp.name, 'j')
        subprocess.run(['cc', '-std=gnu11', '-Wall', '-Werror', '-o', str(cls.bin), str(c)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def cap(self, player=None, avail=0, reserve=0, pressed=0):
        return int(subprocess.run([str(self.bin), '0' if player is None else '1', player or '0', str(avail), str(reserve), str(pressed)],
                                  capture_output=True, text=True, check=True).stdout)

    def test_measured(self):   # no line: half of MemAvailable, 256 to 2048 MiB
        self.assertEqual(self.cap(), 256)   # MemAvailable not known: the old 256
        self.assertEqual(self.cap(avail=300), 256)   # little free: never below the old 256
        self.assertEqual(self.cap(avail=1000), 500)   # a 6 GB phone with 1 GB free takes NieR:Automata's 288 to 368 MiB runs
        self.assertEqual(self.cap(avail=8000), 2048)

    def test_texture_reserve(self):   # half of what is past the texture cache's reserve, never under the old 256
        self.assertEqual(self.cap(avail=1512, reserve=512), 500)
        self.assertEqual(self.cap(avail=600, reserve=512), 256)
        self.assertEqual(self.cap(avail=8000, reserve=1536), 2048)

    def test_pressure(self):   # memory under pressure as the texture cache reads it: the old 256 MiB
        self.assertEqual(self.cap(avail=8000, reserve=512, pressed=1), 256)

    def test_player_wins(self):
        self.assertEqual(self.cap('256'), 256)
        self.assertEqual(self.cap('1024'), 1024)
        self.assertEqual(self.cap('0'), 0)   # joins off
        self.assertEqual(self.cap('512', 8000), 512)
        self.assertEqual(self.cap('-1', 1000), 500)   # -1: the measured cap
        self.assertEqual(self.cap('100000'), 2048)   # held to 2048 MiB

    def test_mem_uses_it(self):
        src = MEM.read_text()
        self.assertIn('vkp_join_mode(set, set ? strtod(e, NULL) : 0)', src)
        self.assertIn('vkp_join_cap_auto(m.avail, m.reserve, m.pressed)', src)
        self.assertIn('vka_tex_join_mem(&m.avail, &m.reserve, &m.pressed)', src)
        self.assertIn('pthread_once(&g_join_once, join_cap_init)', src)


if __name__ == '__main__':
    unittest.main()
