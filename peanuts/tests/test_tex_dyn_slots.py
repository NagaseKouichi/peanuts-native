"""Dynamic texture handles (peanuts-docs/reference/shaders.md, Texture slots picked at run time): the Android replay loads a shader with
Ryujinx's fallback arrays of buffer-texture handles only when its module proves every handle reaching them comes from c2's tables (dm/gfx/vk_android/vka_dynsrc.h,
vka_shader.c dyn_refusal), for every game. A profile key (tex_dyn_slots) said so per game first (OCTOPATH TRAVELER 0, FINAL FANTASY RESONANCE and its Asian release,
CAPTAIN TSUBASA 2: WORLD FIGHTERS, Minecraft Dungeons II, FANTASY LIFE i); the key is gone. The Metal host (nvn_mtl.m) refuses such a shader.

Checked here: that the Vulkan replay reads no profile value for it, and the proof's own test (dm/host/tests t_android_dynsrc) built and run."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
VKA = ROOT / 'dm/gfx/vk_android'


class Replay(unittest.TestCase):
    def test_no_profile_value(self):   # the Vulkan replay decides per shader: no file of it reads the key
        for p in sorted(VKA.glob('*.[ch]')):
            self.assertNotIn('DM_GAME_TEX_DYN_SLOTS', p.read_text(encoding='utf-8', errors='replace'), p.name)
        self.assertIn('vkds_prove(', (VKA / 'vka_shader.c').read_text(encoding='utf-8'))

    @unittest.skipUnless(shutil.which('cc'), 'needs a C compiler')
    def test_proof(self):   # the proof's unit test (dm/host/tests t_android_dynsrc)
        with tempfile.TemporaryDirectory() as d:
            b = Path(d, 't')
            subprocess.run(['cc', '-std=gnu11', '-O1', '-Wall', '-Werror', '-Wno-unused-function', '-I', str(ROOT / 'dm/host'), '-o', str(b),
                            str(ROOT / 'dm/host/tests/t_android_dynsrc.c')], check=True)
            r = subprocess.run([str(b)], capture_output=True, text=True, env={k: v for k, v in os.environ.items() if k != 'DM_VK_SPV_DIR'})
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('all passed', r.stdout)


if __name__ == '__main__':
    unittest.main()
