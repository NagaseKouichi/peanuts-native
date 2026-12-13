"""Check stable Windows pipeline history ordering without a graphics driver."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from windows_pipeline_order import prioritize, RECORD


def row(key, compute=False):
    names = b'a' * 16 + (bytes(16) if compute else b'b' * 16)
    return names + key.to_bytes(8, 'little') + bytes(RECORD - 40)


def trace(key, frame, owner='foreground'):
    return (f'D3D12 history {key:016x} {owner} 4.21 ms, 32 queued\n'
            f'Frame {frame} pipeline {key:016x} hit, prepare 0.01 ms, lookup 4.21 ms\n')


class PipelineOrder(unittest.TestCase):
    def test_only_repeated_foreground_hits_move(self):
        compute = row(5, True)
        source = row(1) + compute + row(2) + row(3) + row(4)
        common = trace(4, 10) + trace(3, 12) + trace(5, 3) + trace(8, 1)
        logs = [common + trace(1, 1) + trace(2, 2), common + trace(2, 2, 'worker')]
        expected = row(4) + compute + row(3) + row(1) + row(2)
        self.assertEqual(prioritize(source, logs), expected)
        self.assertEqual(prioritize(expected, logs), expected)

    def test_ties_and_no_matches_are_stable(self):
        source = row(1) + row(2)
        self.assertEqual(prioritize(source, ['', '']), source)
        self.assertEqual(prioritize(source, [trace(2, 1) + trace(1, 1)] * 2), source)

    def test_preserve_startup_and_compute_slots(self):
        prefix = row(1) + row(2, True) + row(3)
        source = prefix + row(4) + row(5, True) + row(6)
        logs = [trace(6, 800) + trace(1, 1)] * 2
        expected = prefix + row(6) + row(5, True) + row(4)
        self.assertEqual(prioritize(source, logs, keep_first=3), expected)
        self.assertEqual(prioritize(expected, logs, keep_first=3), expected)
        self.assertEqual(prioritize(source, logs, keep_first=6), source)
        for invalid in (-1, 7):
            with self.assertRaises(ValueError):
                prioritize(source, logs, keep_first=invalid)

    def test_invalid_inputs(self):
        for data in (b'', row(1)[:-1], row(1) * 2, bytes(RECORD * 2049)):
            with self.assertRaises(ValueError):
                prioritize(data, ['', ''])
        with self.assertRaises(ValueError):
            prioritize(row(1), [''])


if __name__ == '__main__':
    unittest.main()
