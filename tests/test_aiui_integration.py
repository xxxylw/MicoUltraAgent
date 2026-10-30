"""Synthetic loopback board tests; these are not recorded hardware frames."""
import collections
import gzip
import json
from pathlib import Path
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import unittest

EXECUTABLE = str(Path(sys.argv.pop(1)).resolve())
ACK = bytes([165, 0, 0, 0])


def frame(kind, ident, payload, video=False):
    """Build a synthetic frame using the documented channel format."""
    header = struct.pack('<BBBIH' if video else '<BBBHH', 165, 1, kind, len(payload), ident)
    data = header + payload
    return data + bytes([0 if video else (-sum(data)) & 255])


def exact(conn, count):
    """Read exactly one header or payload from a test client."""
    result = bytearray()
    while len(result) < count:
        part = conn.recv(count - len(result))
        if not part:
            raise EOFError()
        result.extend(part)
    return bytes(result)


def receive(conn, video=False):
    """Decode and validate an outgoing client frame."""
    header = exact(conn, 9 if video else 7)
    sync, user, kind, length, ident = struct.unpack('<BBBIH' if video else '<BBBHH', header)
    if (sync, user) != (165, 1) or length > 1024 * 1024:
        raise ValueError('invalid test client frame')
    body = exact(conn, length + 1)
    if (video and body[-1] != 0) or (not video and sum(header + body) % 256):
        raise ValueError('invalid test client checksum')
    return kind, ident, body[:-1]


def event(ident, content):
    """Wrap a compressed synthetic board event."""
    return frame(4, ident, gzip.compress(json.dumps(content).encode()))


def iat(ident, sn, word, final=False, replace=None, sid='synthetic'):
    """Create one synthetic ASR fragment."""
    text = {'sn': sn, 'ls': final, 'pgs': 'rpl' if replace else 'apd',
            'ws': [{'cw': [{'w': word}]}]}
    if replace:
        text['rg'] = replace
    return event(ident, {'type': 'aiui_event', 'content': {'eventType': 1,
        'info': {'data': [{'params': {'sub': 'iat'}}]},
        'result': {'sid': sid, 'stream_id': 'audio-1', 'text': text}}})


class Board:
    def __init__(self, reconnect=False, drop_ack=False, malformed=False):
        """Start independent synthetic control and face servers."""
        self.stop = threading.Event()
        self.reconnect = reconnect
        self.drop_ack = drop_ack
        self.malformed = malformed
        self.commands = []
        self.acks = collections.Counter()
        self.connections = 0
        self.errors = []
        self.sockets = []
        self.threads = []
        self.active = []
        for video in (False, True):
            server = socket.socket()
            server.bind(('127.0.0.1', 0))
            server.listen()
            server.settimeout(0.1)
            self.sockets.append(server)
            thread = threading.Thread(target=self.serve, args=(server, video), daemon=True)
            self.threads.append(thread)
            thread.start()

    def serve(self, server, video):
        """Accept reconnects and keep protocol failures visible to tests."""
        while not self.stop.is_set():
            try:
                conn, _ = server.accept()
            except socket.timeout:
                continue
            except OSError:
                return
            self.active.append(conn)
            with conn:
                conn.settimeout(0.2)
                try:
                    if video:
                        self.faces(conn)
                    else:
                        self.connections += 1
                        self.control(conn, self.connections)
                except (EOFError, ConnectionError, socket.timeout, OSError):
                    pass
                except Exception as error:
                    self.errors.append(repr(error))

    def control(self, conn, generation):
        """Send corrections, duplicates and optional reconnect/ACK failures."""
        handshakes = 0
        sent = False
        while not self.stop.is_set():
            try:
                kind, ident, payload = receive(conn)
            except socket.timeout:
                continue
            if kind == 255:
                self.acks[ident] += 1
                continue
            if kind == 1:
                handshakes += 1
                if self.drop_ack and handshakes == 1:
                    continue
                ack = frame(255, ident, ACK)
                conn.sendall(ack[:2])
                time.sleep(0.002)
                conn.sendall(ack[2:])
                if not sent:
                    sent = True
                    if self.malformed:
                        conn.sendall(event(50, {'type': 'aiui_event', 'content': {'eventType': 1}}))
                    if self.reconnect and generation == 1:
                        conn.sendall(iat(100, 1, 'before'))
                    else:
                        conn.sendall(iat(100, 1, 'H') + iat(101, 2, 'Hello', replace=[1, 1]))
                        final = iat(102, 3, '', final=True)
                        conn.sendall(final + final)
            elif kind == 5:
                command = json.loads(payload)
                self.commands.append((generation, ident, command))
                if not self.drop_ack or len(self.commands) > 1:
                    conn.sendall(frame(255, ident, ACK))
                if len(self.commands) == 1:
                    conn.sendall(event(103, {'type': 'tts_event', 'content': {'eventType': 0}}))
                    conn.sendall(event(104, {'type': 'tts_event', 'content': {'eventType': 1, 'error': 0}}))
                if self.reconnect and generation == 1:
                    return

    def faces(self, conn):
        """Interleave large image frames and changing face metadata."""
        conn.sendall(frame(7, 1, json.dumps({'format': 1, 'width': 100, 'height': 80}).encode(), True))
        # The first and last wire IDs exercise wrap without losing fresh frames.
        for index, ident in enumerate((65535, 0, 1)):
            image = frame(8, ident, b'x' * 200000, True)
            for offset in range(0, len(image), 4096):
                conn.sendall(image[offset:offset + 4096])
            data = {'list': [{'hasFace': True, 'wakeup': True, 'frameIndex': index,
                'faceState': 2, 'faceInfo': {'faceIndex': 0, 'x': 60, 'y': 20, 'w': 20, 'h': 20}}]}
            conn.sendall(frame(11, (ident + 20) % 65536, json.dumps(data).encode(), True))
        while not self.stop.is_set():
            try:
                receive(conn, True)
            except socket.timeout:
                continue

    def close(self):
        """Close servers and workers after the test client exits."""
        self.stop.set()
        for conn in self.active:
            try:
                conn.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
        for server in self.sockets:
            server.close()
        for thread in self.threads:
            thread.join(timeout=2)


class IntegrationTests(unittest.TestCase):
    def run_board(self, board, *extra):
        """Run the public CLI against a local synthetic board."""
        try:
            args = [EXECUTABLE, '--host', '127.0.0.1', '--port', str(board.sockets[0].getsockname()[1]),
                    '--video-port', str(board.sockets[1].getsockname()[1]), '--run-for-ms', '1400', *extra]
            result = subprocess.run(args, capture_output=True, text=True, timeout=5)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertFalse(board.errors, board.errors)
            return [json.loads(line) for line in result.stderr.splitlines()]
        finally:
            board.close()

    def test_voice_and_faces_without_images(self):
        """Keep face geometry while skipping images and merging final ASR once."""
        board = Board()
        events = self.run_board(board)
        finals = [e for e in events if e['event'] == 'asr.final']
        self.assertEqual([e['text'] for e in finals], ['Hello'])
        faces = [e for e in events if e['event'] == 'faces.frame']
        self.assertTrue(faces)
        self.assertEqual(faces[0]['faces'][0]['offset_px'], [20.0, -10.0])
        self.assertEqual(faces[0]['faces'][0]['track_id'], 0)
        self.assertFalse(any(e['event'] == 'image.frame' for e in events))
        stats = next(e for e in events if e['event'] == 'board.statistics')
        self.assertEqual(stats['faces']['image_frames_skipped'], 3)
        self.assertEqual(stats['faces']['image_bytes_skipped'], 600000)
        self.assertGreaterEqual(stats['control']['duplicates'], 1)
        self.assertGreaterEqual(board.acks[102], 2)

    def test_text_idle_final_and_late_results(self):
        """Finalize without board ls, ignore late results and allow a new session."""
        class IdleBoard(Board):
            def control(self, conn, generation):
                kind, ident, _ = receive(conn)
                if kind != 1:
                    raise ValueError('missing handshake')
                conn.sendall(frame(255, ident, ACK))
                conn.sendall(iat(100, 1, 'Hello'))
                time.sleep(0.2)
                conn.sendall(iat(101, 2, ' world'))
                time.sleep(0.85)
                conn.sendall(iat(102, 3, ' late') + iat(103, 4, '', final=True))
                conn.sendall(iat(104, 1, 'Next', final=True, sid='next'))
                while not self.stop.is_set():
                    try:
                        receive(conn)
                    except socket.timeout:
                        continue
        events = self.run_board(IdleBoard(), '--faces', 'off')
        finals = [e for e in events if e['event'] == 'asr.final']
        self.assertEqual([e['text'] for e in finals], ['Hello world', 'Next'])
        self.assertEqual([e['final_reason'] for e in finals], ['text_idle_timeout', 'board_ls'])
        partial = [e for e in events if e['event'] == 'asr.partial'][-1]
        self.assertGreaterEqual(finals[0]['elapsed_ms'] - partial['elapsed_ms'], 699)
        self.assertLess(finals[0]['elapsed_ms'], finals[1]['elapsed_ms'])

    def test_images_enabled(self):
        """Deliver image bytes only when explicitly enabled."""
        events = self.run_board(Board(), '--images', 'on')
        image = next(e for e in events if e['event'] == 'image.frame')
        self.assertEqual(image['bytes'], 200000)
        stats = next(e for e in events if e['event'] == 'board.statistics')
        self.assertEqual(stats['faces']['image_frames_skipped'], 0)
        self.assertEqual(stats['face_events'], 3)

    def test_tts_parameters(self):
        """Send configured voice and synthesis controls inside the documented command."""
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'tts.json'
            path.write_text(json.dumps({'tts': {'vcn': 'x5_lingxiaotang_flow', 'speed': 60, 'volume': 40}}))
            board = Board()
            self.run_board(board, '--config', str(path), '--tts', 'Voice settings test')
            self.assertEqual(len(board.commands), 1)
            self.assertEqual(board.commands[0][2], {'type': 'tts', 'content': {
                'action': 'start', 'text': 'Voice settings test',
                'parameters': {'vcn': 'x5_lingxiaotang_flow', 'speed': '60', 'volume': '40'}}})

    def test_same_id_retry(self):
        """Retry handshake and commands with the same ID in one connection."""
        board = Board(drop_ack=True)
        events = self.run_board(board, '--tts', 'Test speech', '--ack-timeout-ms', '80')
        self.assertEqual(len(board.commands), 2)
        self.assertEqual(board.commands[0][1:], board.commands[1][1:])
        self.assertTrue(any(e['event'] == 'tts.event' and e['phase'] == 'synthesis_ended' for e in events))
        stats = next(e for e in events if e['event'] == 'board.statistics')
        self.assertGreaterEqual(stats['control']['retries'], 2)

    def test_reconnect_does_not_replay(self):
        """Drop partial ASR and one-shot commands across connection generations."""
        board = Board(reconnect=True)
        events = self.run_board(board, '--tts', 'Once only')
        self.assertGreaterEqual(board.connections, 2)
        self.assertEqual(len(board.commands), 1)
        self.assertEqual([e['text'] for e in events if e['event'] == 'asr.final'], ['Hello'])
        self.assertTrue(any(e['event'] == 'board.connection' and e['epoch'] >= 2 and e['ready'] for e in events))

    def test_stop_and_bad_payload(self):
        """Keep receiving after malformed JSON structure and send a stop command."""
        board = Board(malformed=True)
        events = self.run_board(board, '--stop-tts', '--faces', 'off')
        self.assertEqual(board.commands[0][2]['content']['action'], 'stop')
        self.assertTrue(any(e['event'] == 'protocol.payload_error' for e in events))
        self.assertEqual([e['text'] for e in events if e['event'] == 'asr.final'], ['Hello'])


if __name__ == '__main__':
    unittest.main()
