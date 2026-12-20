"""dm/peanuts/net/pn_trust.c on the PC (Play together, #1195 point 4): a pinned key is taken only for the host it is pinned to, and never past an expired
certificate or one not valid yet. Builds dm/peanuts/net/tests/pn_trust_test.c with the vendored Mbed TLS (-O0, in parallel) and runs it on the test
certificates beside it. Skipped without a C compiler."""
import concurrent.futures
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
NET = ROOT / 'dm/peanuts/net'
MBED = ROOT / 'dm/peanuts/third_party/mbedtls'
CC = shutil.which(os.environ.get('CC', 'cc'))


@unittest.skipUnless(CC, 'no C compiler')
class Trust(unittest.TestCase):
    def test_pins(self):
        flags = ['-O0', '-w', '-I', str(MBED / 'include'), '-I', str(NET), '-DMBEDTLS_USER_CONFIG_FILE="pn_mbedtls_config.h"']
        srcs = sorted((MBED / 'library').glob('*.c')) + [NET / 'pn_trust.c', NET / 'tests/pn_trust_test.c']
        with tempfile.TemporaryDirectory() as d:
            def build(src):
                obj = Path(d) / (src.parent.name + '_' + src.stem + '.o')
                r = subprocess.run([CC, *flags, '-c', str(src), '-o', str(obj)], capture_output=True, text=True)
                return obj, src, r
            with concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 4) as pool:
                done = list(pool.map(build, srcs))
            for obj, src, r in done:
                self.assertEqual(r.returncode, 0, f'{src}: {r.stderr}')
            exe = Path(d) / 'pn_trust_test'
            r = subprocess.run([CC, *[str(o) for o, _, _ in done], '-o', str(exe), '-lpthread'], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            r = subprocess.run([str(exe), str(NET / 'tests')], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('all ok', r.stdout)


if __name__ == '__main__':
    unittest.main()
