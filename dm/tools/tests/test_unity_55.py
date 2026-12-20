"""Unity 5.5 (Ben 10): its Shader and ComputeShader type hashes have layouts, and a compute kernel's DirectX variant is skipped, not unpacked. Synthetic objects, no game files."""
import os
import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / 'dm/gfx/tools'))
_had = os.environ.get('DM_GAME'); os.environ['DM_GAME'] = '0100620012D6E000'   # shader_split loads a profile at import; other tests expect no default game
import shader_split as ss
import unityfs
if _had is None: del os.environ['DM_GAME']
else: os.environ['DM_GAME'] = _had


class Unity55(unittest.TestCase):
    def test_type_hashes_have_layouts(self):
        self.assertEqual(unityfs.KNOWN_TREES[48, bytes.fromhex('4496e93f2179252104401c8dda0a1751')][1], unityfs.SHADER_5_6)
        self.assertEqual(unityfs.KNOWN_TREES[72, bytes.fromhex('781bfaa64a7e305b5de35905f0292fca')][1], unityfs.COMPUTE_2017_4)

    def test_a_directx_compute_variant_is_skipped(self):
        obj = {'m_Name': 'EyeHistogram', 'variants': [{'kernels': [{'name': 'K', 'code': b'DXBC' + bytes(60)}]}]}
        real = unityfs.serialized_objects, ss.unity_program
        seen = []
        unityfs.serialized_objects = lambda *a, **k: iter([(72, 1, obj)])
        ss.unity_program = lambda *a: seen.append(a) or []
        try: out = ss.unity_compute(b'', '/Data/resources.assets', {})
        finally: unityfs.serialized_objects, ss.unity_program = real
        self.assertEqual((out, seen), ([], []))


if __name__ == '__main__':
    unittest.main()
