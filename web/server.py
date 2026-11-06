#!/usr/bin/env python3
"""Local stage-three panel; one C++ subprocess owns all board connections."""
import argparse
import collections
import json
from pathlib import Path
import signal
import struct
import subprocess
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlsplit

from rolling_log import RollingLog

ROOT = Path(__file__).resolve().parent
REPO = ROOT.parent


class BoundedRecords:
    def __init__(self, maxlen, max_bytes):
        """Evict oldest records by both count and encoded payload bytes."""
        self.maxlen = maxlen
        self.max_bytes = max_bytes
        self.bytes = 0
        self.items = collections.deque()

    def append(self, value, size):
        """Keep recent records without allowing a large payload to fill memory."""
        if size > self.max_bytes:
            return
        while self.items and (len(self.items) >= self.maxlen or self.bytes + size > self.max_bytes):
            _, previous_size = self.items.popleft()
            self.bytes -= previous_size
        self.items.append((value, size))
        self.bytes += size

    def __len__(self):
        return len(self.items)

    def __iter__(self):
        return (value for value, _ in self.items)

    def __getitem__(self, index):
        return self.items[index][0]


class Bridge:
    def __init__(self, command, log_path):
        """Keep bounded history and only the latest camera frame."""
        self.condition = threading.Condition()
        self.command_lock = threading.Lock()
        self.events = BoundedRecords(512, 2 * 1024 * 1024)
        self.history = BoundedRecords(100, 1024 * 1024)
        self.connections = {}
        self.latest_faces = None
        self.latest_asr = None
        self.latest_context = None
        self.latest_vision = None
        self.latest_agent = None
        self.latest_model = None
        self.latest_robot = None
        self.latest_vad = None
        self.frame = None
        self.sequence = 0
        self.frame_sequence = 0
        self.alive = False
        self.event_log = RollingLog(str(log_path).replace('.jsonl', '-events.jsonl'))
        self.log = RollingLog(log_path)
        try:
            self.process = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                            stderr=subprocess.PIPE, bufsize=0)
        except Exception:
            self.log.close()
            self.event_log.close()
            raise
        self.alive = True
        self.reader = threading.Thread(target=self.read, daemon=True)
        self.reader.start()
        self.log_reader = threading.Thread(target=self.read_logs, daemon=True)
        self.log_reader.start()

    def publish(self, event):
        """Assign a local timestamp and wake independent browser subscribers."""
        with self.condition:
            event['server_ms'] = int(time.monotonic() * 1000)
            if event['event'] == 'vad.event':
                event['epoch'] = self.connections.get('control', {}).get('epoch')
            self.sequence += 1
            encoded = (json.dumps(event, ensure_ascii=False) + '\n').encode('utf-8')
            self.events.append((self.sequence, event), len(encoded))
            self.event_log.write(encoded)
            name = event['event']
            if name == 'board.connection':
                self.connections[event['channel']] = event
                if event['channel'] == 'faces' and not event['ready']:
                    self.frame = None
                    self.latest_faces = None
                if event['channel'] == 'control' and not event['ready']:
                    self.latest_asr = None
                    self.latest_vad = None
            elif name == 'faces.frame':
                self.latest_faces = event
            elif name in ('tool.started', 'tool.result', 'agent.step', 'agent.notice', 'model.repair'):
                self.history.append(event, len(encoded))
            elif name in ('robot.task', 'robot.confirmation'):
                if name == 'robot.task': self.latest_robot = event
                self.history.append(event, len(encoded))
            elif name == 'vision.snapshot':
                self.latest_vision = event
            elif name == 'context.snapshot':
                self.latest_context = event
            elif name == 'agent.state':
                self.latest_agent = event
                if event['phase'] in ('listening', 'error') and event.get('reason') not in ('greeting_completed', 'answer_completed'):
                    self.latest_model = None
            elif name == 'model.delta':
                if self.latest_model is None or self.latest_model['turn_id'] != event['turn_id']:
                    self.latest_model = {'turn_id': event['turn_id'], 'text': '', 'done': False}
                self.latest_model['text'] = (self.latest_model['text'] + event['text'])[-32768:]
            elif name == 'model.cancelled':
                self.latest_model = None
                self.history.append(event, len(encoded))
            elif name == 'agent.input':
                self.history.append(event, len(encoded))
            elif name == 'model.done':
                self.latest_model = {'turn_id': event['turn_id'], 'text': event['text'], 'done': True}
                self.history.append(event, len(encoded))
            elif name == 'vad.event':
                self.latest_vad = event
            elif name.startswith('asr.'):
                self.latest_asr = event if name == 'asr.partial' else None
                if name == 'asr.final':
                    self.history.append(event, len(encoded))
            elif name in ('web.command', 'tts.event', 'command.ack', 'web.marker'):
                self.history.append(event, len(encoded))
            self.condition.notify_all()

    def snapshot(self):
        """Return current state, without replaying commands or stale animation."""
        with self.condition:
            return {'event': 'web.snapshot', 'sequence': self.sequence, 'alive': self.alive,
                    'connections': self.connections.copy(), 'faces': self.latest_faces,
                    'partial': self.latest_asr, 'history': list(self.history),
                    'context': self.latest_context, 'agent': self.latest_agent, 'model': self.latest_model,
                    'vision': self.latest_vision, 'robot': self.latest_robot,
                    'vad': self.latest_vad, 'server_now_ms': int(time.monotonic() * 1000),
                    'storage': {'runtime_log': self.log.stats(), 'event_log': self.event_log.stats(),
                                'event_limit': self.events.maxlen, 'history_limit': self.history.maxlen,
                                'event_bytes': self.events.bytes, 'history_bytes': self.history.bytes,
                                'event_byte_limit': self.events.max_bytes,
                                'history_byte_limit': self.history.max_bytes,
                                'video_recording': False}}

    def read_logs(self):
        """Drain child stderr separately so disk speed cannot block the C++ event loop."""
        try:
            while True:
                line = self.process.stderr.readline(256 * 1024)
                if not line:
                    return
                self.log.write(line)
        except OSError:
            pass

    def read_exact(self, length):
        """Read one bounded packet field from the child stdout pipe."""
        data = bytearray()
        while len(data) < length:
            chunk = self.process.stdout.read(length - len(data))
            if not chunk:
                raise EOFError()
            data.extend(chunk)
        return bytes(data)

    def read(self):
        """Consume framed JSON/JPEG continuously, independently of browser speed."""
        try:
            while True:
                meta_size, image_size = struct.unpack('!II', self.read_exact(8))
                if meta_size > 1024 * 1024 or image_size > 8 * 1024 * 1024:
                    raise ValueError('IPC packet exceeds limit')
                event = json.loads(self.read_exact(meta_size))
                image = self.read_exact(image_size)
                if image:
                    with self.condition:
                        self.frame_sequence += 1
                        self.frame = (image, self.frame_sequence, event['epoch'],
                                      int(time.monotonic() * 1000))
                    continue
                self.publish(event)
        except (EOFError, OSError, ValueError):
            with self.condition:
                self.alive = False
                self.frame = None
                self.latest_faces = None
                self.connections.clear()
            self.publish({'event': 'web.disconnected'})

    def command(self, value):
        """Validate and submit once; a disconnected child never queues commands."""
        action = value.get('action')
        if action not in ('speak', 'stop', 'marker', 'confirm_idle'):
            raise ValueError('Unsupported action')
        text = value.get('text', '')
        if not isinstance(text, str) or len(text.encode()) > 16000:
            raise ValueError('Text must be at most 16000 UTF-8 bytes')
        if action == 'marker':
            if not text.strip() or len(text) > 200:
                raise ValueError('Marker must contain 1..200 characters')
            self.publish({'event': 'web.marker', 'text': text})
            return
        if action == 'speak' and not text.strip():
            raise ValueError('Enter text to speak')
        with self.command_lock:
            with self.condition:
                ready = self.connections.get('control', {}).get('ready', False)
            if not self.alive or self.process.poll() is not None or not ready:
                raise ValueError('Board is not connected')
            self.process.stdin.write((json.dumps(value, ensure_ascii=False) + '\n').encode())
            self.process.stdin.flush()

    def close(self):
        """Stop the sole board client and wait for normal C++ shutdown."""
        if self.process.poll() is None:
            self.process.terminate()
            try:
                self.process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait()
        self.reader.join(timeout=2)
        self.log_reader.join(timeout=2)
        for pipe in (self.process.stdin, self.process.stdout, self.process.stderr):
            pipe.close()
        self.log.close()
        self.event_log.close()


class Handler(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *args):
        """Avoid recording recognized text or repeated image requests in access logs."""

    def reply(self, status, body, content_type='application/json', headers=None):
        """Send a finite uncached response."""
        self.send_response(status)
        self.send_header('Content-Type', content_type)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        self.send_header('X-Content-Type-Options', 'nosniff')
        for key, value in (headers or {}).items():
            self.send_header(key, str(value))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        """Serve fixed assets, current JPEG, health and event stream."""
        path = urlsplit(self.path).path
        if path in ('/', '/app.js', '/style.css'):
            name, content_type = {'/': ('index.html', 'text/html; charset=utf-8'),
                                  '/app.js': ('app.js', 'text/javascript; charset=utf-8'),
                                  '/style.css': ('style.css', 'text/css; charset=utf-8')}[path]
            return self.reply(200, (ROOT / name).read_bytes(), content_type)
        if path == '/api/state':
            return self.reply(200, json.dumps(self.server.bridge.snapshot()).encode())
        if path == '/frame.jpg':
            with self.server.bridge.condition:
                frame = self.server.bridge.frame
            if not frame or int(time.monotonic() * 1000) - frame[3] > 1500:
                return self.reply(503, b'{"error":"No fresh image"}')
            image, sequence, epoch, received = frame
            return self.reply(200, image, 'image/jpeg', {'X-Frame-Seq': sequence,
                              'X-Frame-Epoch': epoch, 'X-Received-Ms': received})
        if path == '/events':
            return self.events()
        self.reply(404, b'{}')

    def events(self):
        """Stream bounded state updates; a slow browser resynchronizes via snapshot."""
        bridge = self.server.bridge
        self.send_response(200)
        self.send_header('Content-Type', 'text/event-stream')
        self.send_header('Cache-Control', 'no-store')
        self.send_header('Connection', 'close')
        self.end_headers()
        self.connection.settimeout(10)
        self.close_connection = True
        snapshot = bridge.snapshot()
        cursor = snapshot['sequence']
        last_heartbeat = 0
        try:
            self.wfile.write(('data: ' + json.dumps(snapshot) + '\n\n').encode())
            self.wfile.flush()
            while not self.server.stopping:
                with bridge.condition:
                    if bridge.sequence == cursor:
                        bridge.condition.wait(timeout=2)
                    if bridge.events and cursor < bridge.events[0][0] - 1:
                        snapshot = bridge.snapshot()
                        pending = [(snapshot['sequence'], snapshot)]
                    else:
                        pending = [(seq, event) for seq, event in bridge.events if seq > cursor]
                for cursor, event in pending:
                    self.wfile.write(('data: ' + json.dumps(event, ensure_ascii=False) + '\n\n').encode())
                if time.monotonic() - last_heartbeat >= 2:
                    self.wfile.write(b'data: {"event":"web.heartbeat"}\n\n')
                    last_heartbeat = time.monotonic()
                self.wfile.flush()
        except (OSError, TimeoutError):
            pass

    def do_POST(self):
        """Accept local same-origin manual test commands only."""
        if self.path != '/api/command':
            return self.reply(404, b'{}')
        origin = self.headers.get('Origin')
        if origin and origin != 'http://' + self.headers.get('Host', ''):
            return self.reply(403, b'{"error":"Origin rejected"}')
        try:
            length = int(self.headers.get('Content-Length', '0'))
            if not 0 < length <= 32768 or 'application/json' not in self.headers.get('Content-Type', ''):
                raise ValueError('Expected a bounded JSON request')
            self.connection.settimeout(3)
            value = json.loads(self.rfile.read(length))
            if not isinstance(value, dict):
                raise ValueError('Expected an object')
            self.server.bridge.command(value)
        except (ValueError, OSError) as error:
            return self.reply(400, json.dumps({'error': str(error)}).encode())
        self.reply(202, b'{"accepted":true}')


def main():
    """Bind loopback before starting one C++ child; never auto-replay a command."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', type=int, default=8765)
    parser.add_argument('--config', type=Path, default=REPO / 'config/local.json')
    parser.add_argument('--host', help='Override board IP from config')
    parser.add_argument('--board-port', type=int)
    parser.add_argument('--video-port', type=int)
    parser.add_argument('--executable', type=Path, default=REPO / 'build/default/micoultra-agent')
    parser.add_argument('--offline', action='store_true')
    parser.add_argument('--log-dir', type=Path, default=REPO / 'logs')
    args = parser.parse_args()
    server = ThreadingHTTPServer(('127.0.0.1', args.port), Handler)
    server.daemon_threads = True
    server.stopping = False
    log_path = args.log_dir / 'stage3-web-runtime.jsonl'
    log_path.parent.mkdir(parents=True, exist_ok=True)
    command = [str(args.executable.resolve()), '--web-stdio']
    if args.config.exists():
        command += ['--config', str(args.config.resolve())]
    elif args.config != REPO / 'config/local.json':
        server.server_close()
        parser.error('Config file does not exist')
    for option, value in [('--host', args.host), ('--port', args.board_port), ('--video-port', args.video_port)]:
        if value is not None:
            command += [option, str(value)]
    if args.offline:
        command.append('--offline')
    bridge = Bridge(command, log_path)
    server.bridge = bridge
    def stop(*_):
        raise KeyboardInterrupt()
    signal.signal(signal.SIGTERM, stop)
    print(f'Panel: http://127.0.0.1:{server.server_port}\nLogs: {log_path}', flush=True)
    try:
        server.serve_forever(poll_interval=.2)
    except KeyboardInterrupt:
        pass
    finally:
        server.stopping = True
        bridge.close()
        with bridge.condition:
            bridge.condition.notify_all()
        server.server_close()


if __name__ == '__main__':
    main()
