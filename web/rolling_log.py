"""Bounded asynchronous log output with a fixed disk footprint."""
import collections
from pathlib import Path
import threading


class RollingLog:
    def __init__(self, path, max_bytes=5 * 1024 * 1024, backups=3,
                 queue_bytes=1024 * 1024, queue_records=128):
        """Keep one current file, fixed backups and a byte/count bounded write queue."""
        self.path = Path(path)
        self.max_bytes = max_bytes
        self.backups = backups
        self.queue_limit = queue_bytes
        self.record_limit = queue_records
        self.condition = threading.Condition()
        self.pending = collections.deque()
        self.queued_bytes = 0
        self.dropped = 0
        self.errors = 0
        self.closed = False
        self.file = None
        self.worker = threading.Thread(target=self.run, daemon=True)
        self.worker.start()

    def write(self, data):
        """Enqueue without waiting for disk; count dropped or oversized records."""
        if isinstance(data, str):
            data = data.encode('utf-8')
        with self.condition:
            if (self.closed or len(data) > min(self.max_bytes, 256 * 1024)
                    or len(self.pending) >= self.record_limit
                    or self.queued_bytes + len(data) > self.queue_limit):
                self.dropped += 1
                return
            self.pending.append(data)
            self.queued_bytes += len(data)
            self.condition.notify()

    def append(self, data):
        """Rotate before writing so each managed file stays within its byte limit."""
        if self.file is None:
            self.file = self.path.open('ab', buffering=0)
        if self.file.tell() + len(data) > self.max_bytes:
            self.file.close()
            self.file = None
            for index in range(self.backups, 0, -1):
                source = self.path if index == 1 else Path(f'{self.path}.{index - 1}')
                target = Path(f'{self.path}.{index}')
                if source.exists():
                    source.replace(target)
            self.file = self.path.open('wb', buffering=0)
        self.file.write(data)

    def run(self):
        """Drain on one background thread; disk failures never stop board consumption."""
        try:
            while True:
                with self.condition:
                    while not self.pending and not self.closed:
                        self.condition.wait()
                    if not self.pending:
                        return
                    data = self.pending.popleft()
                    self.queued_bytes -= len(data)
                try:
                    self.append(data)
                except OSError:
                    with self.condition:
                        self.errors += 1
                    if self.file is not None:
                        self.file.close()
                        self.file = None
        finally:
            if self.file is not None:
                self.file.close()
                self.file = None

    def stats(self):
        """Expose overload counters rather than silently implying complete logs."""
        with self.condition:
            return {'queued_records': len(self.pending), 'queued_bytes': self.queued_bytes,
                    'dropped': self.dropped, 'errors': self.errors,
                    'max_file_bytes': self.max_bytes, 'backups': self.backups}

    def close(self):
        """Allow a short bounded drain; a stuck disk cannot indefinitely block shutdown."""
        with self.condition:
            self.closed = True
            self.condition.notify_all()
        self.worker.join(timeout=3)
