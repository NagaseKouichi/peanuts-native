"""Check paired host and DXGI window accounting."""

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from windows_frame_timing import event_intervals, summarize


def window(end, gaps=0, errors=0):
    return ['[timing] Host present intervals: P50 16.70 ms, P95 18.10 ms, mean 20.00 ms',
            f'[timing] DXGI display at host frame {end}: {120 - gaps} observed frame changes '
            f'over 120 refreshes, 0 extra refreshes between consecutive present IDs, '
            f'{gaps} unobserved present IDs, {errors} failed polls']


class FrameTimingTest(unittest.TestCase):
    def test_run_and_gaps(self):
        rows = window(120) + window(240, 1) + window(360) + window(480) + window(600, errors=1)
        fps, p95, counts, longest, _, _ = summarize(rows, 1, 600)
        self.assertEqual((fps, p95), (50, 18.1))
        self.assertEqual(counts, (599, 600, 0, 1, 1))
        self.assertEqual(longest, 240)

    def test_host_only_rejects_readbacks_and_missing_windows(self):
        rows = [window(120)[0], '[nvn] Guest presents 120',
                '[nvn] Captured guest NVN frame 120',
                window(240)[0].replace('20.00', '30.00'), '[nvn] Guest presents 240']
        self.assertEqual(summarize(rows, 1, 120, host_only=True)[:2], (50, 18.1))
        with self.assertRaisesRegex(ValueError, '121 follows a screenshot'):
            summarize(rows, 121, 240, host_only=True)
        del rows[2]
        self.assertEqual(summarize(rows, 1, 240, host_only=True)[:2], (40, 18.1))
        with self.assertRaisesRegex(ValueError, 'Missing window'):
            summarize(rows[:-1], 1, 240, host_only=True)

    def test_capture_boundary(self):
        rows = window(120) + ['[nvn] Captured guest NVN frame 120',
                              'Guest frame 121 interval 40.00 ms',
                              'Guest frame 122 interval 24.00 ms',
                              'Guest frame 123 interval 23.99 ms',
                              'Guest frame 241 interval 39.00 ms'] + window(240)
        self.assertEqual(summarize(rows, 121, 240)[4:], ({122: 24.0}, 1))

    def test_event_moving_between_windows(self):
        for start in (119, 122):
            rows = [f'Frame {start} hitch 26.4 ms, texture uploads 4 (0.40 ms), bindings 1.20 ms, 352 draws,',
                    f'Guest frame {start} interval 26.40 ms', f'Captured guest NVN frame {start}',
                    f'Guest frame {start+1} interval 32.00 ms', f'Guest frame {start+2} interval 24.00 ms',
                    f'Guest frame {start+3} interval 40.00 ms', '[nvn] Guest presents 120', '[nvn] Guest presents 240']
            self.assertEqual(event_intervals(rows, 110, 130, 352, 4, 3),
                             (start, {start: 26.4, start+2: 24.0}, 1))
            for invalid in [rows[1:], rows + rows[:1], rows[:-1], rows[:-2] + rows[-1:],
                            rows[:1] + rows[2:], rows * 2]:
                with self.assertRaises(ValueError):
                    event_intervals(invalid, 110, 130, 352, 4, 3)

    def test_incomplete(self):
        for rows in [window(120) * 2, window(120)[1:], window(120)[:1], window(240),
                     window(120)[:1] + window(120)]:
            with self.assertRaises(ValueError):
                summarize(rows, 1, 120)
        with self.assertRaises(ValueError):
            summarize(window(120), 2, 120)


if __name__ == '__main__':
    unittest.main()
