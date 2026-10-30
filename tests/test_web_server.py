"""Synthetic web integration; no real camera, voice or speaker is used."""
import importlib.util
import json
from pathlib import Path
import sys
import tempfile
import threading
import time
import unittest
import urllib.request
import urllib.error

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'web'))

from server import Bridge, Handler, ThreadingHTTPServer

REPO = Path(__file__).resolve().parent.parent
EXECUTABLE = str(Path(sys.argv.pop(1)).resolve()) if len(sys.argv) > 1 else str(REPO / 'build/default/micoultra-agent')
saved_args = sys.argv[:]
sys.argv = ['test', EXECUTABLE]
spec = importlib.util.spec_from_file_location('board_tests', REPO / 'tests/test_aiui_integration.py')
board_tests = importlib.util.module_from_spec(spec)
spec.loader.exec_module(board_tests)
sys.argv = saved_args


class WebTests(unittest.TestCase):
    def setUp(self):
        """Run one real C++ child against a synthetic board and a local HTTP server."""
        self.board = board_tests.Board()
        self.temp = tempfile.TemporaryDirectory()
        command = [EXECUTABLE, '--web-stdio', '--host', '127.0.0.1',
                   '--port', str(self.board.sockets[0].getsockname()[1]),
                   '--video-port', str(self.board.sockets[1].getsockname()[1])]
        self.bridge = Bridge(command, Path(self.temp.name) / 'test.jsonl')
        self.server = ThreadingHTTPServer(('127.0.0.1', 0), Handler)
        self.server.daemon_threads = True
        self.server.stopping = False
        self.server.bridge = self.bridge
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()
        self.url = f'http://127.0.0.1:{self.server.server_port}'

    def tearDown(self):
        """Close the client before the synthetic board and release all local resources."""
        self.server.stopping = True
        self.bridge.close()
        self.server.shutdown()
        self.server.server_close()
        self.thread.join()
        self.board.close()
        self.temp.cleanup()

    def wait_for(self, predicate):
        """Wait briefly for a real IPC event instead of assuming a fixed delay."""
        deadline = time.monotonic() + 4
        while time.monotonic() < deadline:
            if predicate():
                return
            time.sleep(.02)
        self.fail('Expected event did not arrive')

    def request(self, path, data=None, headers=None):
        """Read one finite HTTP response."""
        body = None if data is None else json.dumps(data).encode()
        request = urllib.request.Request(self.url + path, data=body,
                                         headers=headers or {'Content-Type': 'application/json'})
        return urllib.request.urlopen(request, timeout=3)

    def test_removed_vision_permission_command_is_rejected(self):
        """There is no runtime permission switch; stale pages cannot issue that command."""
        with self.assertRaises(urllib.error.HTTPError) as error:
            self.request('/api/command', {'action': 'set_vision', 'enabled': True})
        self.assertEqual(error.exception.code, 400)
        self.assertFalse(self.board.commands)

    def test_real_ipc_to_browser_and_manual_commands(self):
        """Display ASR/faces/images, reject invalid commands and send TTS only once."""
        self.wait_for(lambda: self.bridge.frame is not None and len(self.bridge.history) > 0)
        with self.request('/api/state') as response:
            state = json.load(response)
        self.assertTrue(state['alive'])
        self.assertEqual(state['history'][0]['text'], 'Hello')
        self.assertEqual(state['faces']['faces'][0]['track_id'], 0)
        self.bridge.publish({'event': 'vad.event', 'face_id': '0', 'status': '1'})
        snapshot = self.bridge.snapshot()
        self.assertEqual(snapshot['vad']['face_id'], '0')
        self.assertEqual(snapshot['vad']['epoch'], snapshot['connections']['control']['epoch'])
        self.assertGreaterEqual(snapshot['server_now_ms'], snapshot['vad']['server_ms'])
        with self.request('/frame.jpg') as response:
            self.assertEqual(response.read(), b'x' * 200000)
            self.assertEqual(response.headers['Content-Type'], 'image/jpeg')
        with self.request('/events') as response:
            line = response.readline().decode()
            self.assertEqual(json.loads(line[6:])['event'], 'web.snapshot')
        with self.request('/api/command', {'action': 'speak', 'text': 'Test', 'request_id': 'test-1'}) as response:
            self.assertEqual(response.status, 202)
        self.wait_for(lambda: any(e.get('request_id') == 'test-1' for e in self.bridge.history))
        self.wait_for(lambda: len(self.board.commands) >= 1)
        self.assertEqual(len(self.board.commands), 1)
        self.assertEqual(self.board.commands[0][2]['content']['text'], 'Test')
        with self.request('/api/command', {'action': 'stop', 'request_id': 'test-2'}):
            pass
        self.wait_for(lambda: len(self.board.commands) == 2)
        self.assertEqual(self.board.commands[1][2]['content']['action'], 'stop')
        for data in [{'action': 'move'}, {'action': 'speak', 'text': ''}, {'action': 'speak', 'text': 'a' * 17000}]:
            with self.assertRaises(urllib.error.HTTPError) as error:
                self.request('/api/command', data)
            self.assertEqual(error.exception.code, 400)
        with self.assertRaises(urllib.error.HTTPError) as error:
            self.request('/api/command', {'action': 'stop'}, {'Origin': 'http://example.com', 'Content-Type': 'application/json'})
        self.assertEqual(error.exception.code, 403)
        with self.request('/api/command', {'action': 'marker', 'text': 'Heard playback'}):
            pass
        self.assertEqual(self.bridge.history[-1]['event'], 'web.marker')
        with self.request('/') as response:
            self.assertIn('id="conversation-title"', response.read().decode())
        self.assertFalse(self.board.errors, self.board.errors)
        self.assertEqual(self.board.connections, 1)

    def test_stale_frame_and_disconnection(self):
        """Clear failed connections and reject commands rather than replaying them."""
        self.wait_for(lambda: self.bridge.frame is not None)
        with self.bridge.condition:
            image, sequence, epoch, _ = self.bridge.frame
            self.bridge.frame = (image, sequence, epoch, 0)
        with self.assertRaises(urllib.error.HTTPError) as error:
            self.request('/frame.jpg')
        self.assertEqual(error.exception.code, 503)
        self.bridge.process.terminate()
        self.wait_for(lambda: not self.bridge.alive)
        self.assertIsNone(self.bridge.frame)
        self.assertFalse(self.bridge.connections)
        with self.assertRaises(urllib.error.HTTPError):
            self.request('/api/command', {'action': 'speak', 'text': 'Must not replay'})

    def test_robot_task_is_retained_in_snapshot_and_history(self):
        """Robot results survive browser reconnect without replaying motion."""
        task = {'event': 'robot.task', 'task_id': 'synthetic-robot', 'state': 'running', 'mode': 'simulated', 'target': 'demo'}
        self.bridge.publish(task)
        self.bridge.publish({'event': 'robot.confirmation', 'state': 'pending_confirmation', 'target': 'demo'})
        with self.request('/api/state') as response:
            state = json.load(response)
        self.assertEqual(state['robot']['task_id'], 'synthetic-robot')
        self.assertEqual(state['robot']['state'], 'running')
        self.assertTrue(any(e['event'] == 'robot.confirmation' for e in state['history']))
        self.assertFalse(self.board.commands)


if __name__ == '__main__':
    unittest.main()
