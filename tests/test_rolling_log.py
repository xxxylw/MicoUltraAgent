"""Verify fixed disk retention and bounded asynchronous buffering."""
from pathlib import Path
import sys
import tempfile
import threading
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'web'))

from rolling_log import RollingLog
from server import BoundedRecords


class RollingLogTests(unittest.TestCase):
    def test_record_ring_evicts_by_bytes_and_count(self):
        """Large transcripts cannot bypass the byte limit of the recent-event ring."""
        ring = BoundedRecords(3, 10)
        ring.append('old', 6)
        ring.append('new', 6)
        self.assertEqual(list(ring), ['new'])
        self.assertEqual(ring.bytes, 6)
        for value in range(10):
            ring.append(value, 1)
        self.assertEqual(list(ring), [7, 8, 9])
        self.assertEqual(ring.bytes, 3)
        ring.append('too large', 11)
        self.assertEqual(list(ring), [7, 8, 9])

    def test_rotation_retains_only_latest_records(self):
        """Each file stays bounded and older records are replaced on rollover."""
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'events.jsonl'
            log = RollingLog(path, max_bytes=50, backups=2, queue_bytes=10000)
            for index in range(30):
                log.write(f'{index:02d}abcdefgh\n')
            log.close()
            files = list(Path(directory).iterdir())
            self.assertEqual(len(files), 3)
            self.assertTrue(all(p.stat().st_size <= 50 for p in files))
            text = ''.join(p.read_text() for p in files)
            self.assertIn('29abcdefgh', text)
            self.assertNotIn('00abcdefgh', text)
            self.assertEqual(log.stats()['dropped'], 0)

    def test_slow_disk_does_not_grow_queue(self):
        """A blocked writer leaves producers responsive and reports dropped logs."""
        with tempfile.TemporaryDirectory() as directory:
            entered, release = threading.Event(), threading.Event()
            log = RollingLog(Path(directory) / 'events.jsonl', queue_bytes=20, queue_records=2)
            original = log.append
            def blocked(data):
                entered.set()
                release.wait(timeout=3)
                original(data)
            log.append = blocked
            log.write('first\n')
            self.assertTrue(entered.wait(timeout=1))
            for _ in range(1000):
                log.write('123456789\n')
            stats = log.stats()
            self.assertLessEqual(stats['queued_bytes'], 20)
            self.assertLessEqual(stats['queued_records'], 2)
            self.assertGreater(stats['dropped'], 0)
            release.set()
            log.close()

    def test_disk_error_is_counted_without_stopping_producer(self):
        """A missing directory counts write failures instead of crashing the consumer."""
        with tempfile.TemporaryDirectory() as directory:
            log = RollingLog(Path(directory) / 'missing' / 'events.jsonl')
            log.write('record\n')
            log.close()
            self.assertEqual(log.stats()['errors'], 1)


if __name__ == '__main__':
    unittest.main()
