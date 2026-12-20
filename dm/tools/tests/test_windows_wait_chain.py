"""Check interval accounting in Windows guest wait traces."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from windows_wait_chain import read_log, summarize


def event(tid, frame, start, signal, end, producer, kind='address'):
    return (f'[timing] Wait chain {kind} thread {tid} frame {frame} start {start} '
            f'signal {signal} end {end} producer {producer} Hz 1000')


class WaitChain(unittest.TestCase):
    def test_yield_modes(self):
        events = read_log([
            event(1, 4, 1, 11, 11, 2),
            event(2, 0, 1, 0, 6, 0, 'yield') + ' requested -2 ns',
            event(2, 0, 6, 0, 11, 0, 'yield-hint') + ' requested -1 ns',
        ])
        self.assertEqual([e.requested_ns for e in events[2]], [-2, -1])
        self.assertEqual(summarize(events, 5, 5, 4)[1], {
            ('0x1', '0x2', 'yield'): 5,
            ('0x1', '0x2', 'yield-hint'): 5,
        })

    def test_nested_boundaries(self):
        events = read_log([
            event(2, 0, 16, 21, 25, 3),
            event(3, 0, 14, 0, 18, 0, 'yield'),
            event(1, 40, 10, 20, 22, 2),
            event(2, 0, 5, 0, 12, 0, 'sleep'),
            event(1, 41, 24, 30, 31, 2),
        ])
        count, totals = summarize(events, 41, 41, 4)
        self.assertEqual(count, 1)
        self.assertEqual(totals, {
            ('0x1', 'wake to return'): 2,
            ('0x1', '0x2', 'sleep'): 2,
            ('0x1', '0x2', 'unclassified'): 4,
            ('0x1', '0x2', '0x3', 'yield'): 2,
            ('0x1', '0x2', '0x3', 'unclassified'): 2,
        })

    def test_graphics_grant_clipped_to_producer_window(self):
        events = read_log([
            event(1, 40, 10, 20, 22, 2),
            'Graphics wait thread 2 start 8 end 25 Hz 1000 grant 17 owner queue_submit caller texture_initialize',
        ])
        self.assertEqual(summarize(events, 41, 41, 4), (1, {
            ('0x1', 'wake to return'): 2,
            ('0x1', '0x2', 'graphics queue texture_initialize behind queue_submit'): 7,
            ('0x1', '0x2', 'graphics grant to return texture_initialize'): 3,
        }))
        with self.assertRaises(ValueError):
            read_log(['Graphics wait thread 2 start 8 end 25 Hz 1000 grant 26 owner a caller b'])

    def test_graphics_wait_inside_work_gap(self):
        events = read_log([
            event(1, 40, 10, 20, 22, 2),
            '[timing] Graphics wait thread 2 start 15 end 25 Hz 1000',
            '[timing] Work gap thread 2 start 5 end 30 Hz 1000 cycles 400 svc 34 to 35',
        ])
        count, totals = summarize(events, 41, 41, 4)
        self.assertEqual(count, 1)
        self.assertEqual(totals, {
            ('0x1', 'wake to return'): 2,
            ('0x1', '0x2', 'graphics-lock'): 5,
            ('0x1', '0x2', 'unclassified'): 5,
        })

    def test_missing_signal_and_threshold(self):
        events = read_log([event(1, 2, 10, 0, 14, 0), event(1, 3, 16, 18, 19, 3)])
        self.assertEqual(summarize(events, 1, 4, 4), (1, {('0x1', 'unattributed wait'): 4}))

    def test_producer_wakes_after_presenter_starts_waiting(self):
        events = read_log([event(1, 5, 15, 22, 23, 2), event(2, 0, 7, 12, 18, 3)])
        count, totals = summarize(events, 6, 6, 4)
        self.assertEqual(count, 1)
        self.assertEqual(totals, {
            ('0x1', 'wake to return'): 1,
            ('0x1', '0x2', 'wake to return'): 3,
            ('0x1', '0x2', 'unclassified'): 4,
        })

    def test_sleep_deadline_inside_and_before_observed_waits(self):
        events = read_log([
            event(1, 8, 13, 21, 22, 2) + ' requested 0 ns',
            event(2, 0, 10, 0, 20, 0, 'sleep') + ' requested 5000001 ns',
            event(1, 9, 29, 34, 34, 2),
            event(2, 0, 24, 0, 34, 0, 'sleep') + ' requested 3000000 ns',
        ])
        count, totals = summarize(events, 9, 10, 4)
        self.assertEqual(count, 2)
        self.assertEqual(totals, {
            ('0x1', '0x2', 'requested sleep'): 3,
            ('0x1', '0x2', 'sleep overrun'): 9,
            ('0x1', '0x2', 'unclassified'): 1,
            ('0x1', 'wake to return'): 1,
        })

    def test_service_lock_and_call_clipped_to_presenter(self):
        events = read_log([
            event(1, 7, 11, 25, 26, 2),
            event(2, 0, 9, 0, 14, 0, 'service-lock'),
            event(2, 0, 14, 0, 17, 0, 'svc-21'),
            event(2, 0, 20, 0, 31, 0, 'svc-1a'),
        ])
        self.assertEqual(summarize(events, 8, 8, 4), (1, {
            ('0x1', '0x2', 'service-lock'): 3,
            ('0x1', '0x2', 'svc-21'): 3,
            ('0x1', '0x2', 'svc-1a'): 5,
            ('0x1', '0x2', 'unclassified'): 3,
            ('0x1', 'wake to return'): 1,
        }))

    def test_inconsistent_run(self):
        for lines in ([], [event(1, 1, 13, 14, 15, 2), event(1, 2, 14, 16, 17, 3)],
                      [event(1, 1, 10, 16, 14, 3)]):
            with self.assertRaises(ValueError):
                read_log(lines)


if __name__ == '__main__':
    unittest.main()
