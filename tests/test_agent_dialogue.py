"""Real C++ dialogue against local TLS/SSE and binary board fixtures; no cloud or motion."""
import base64
import http.server
import json
from pathlib import Path
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import unittest
import urllib.request

EXECUTABLE = str(Path(sys.argv.pop(1)).resolve())
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'web'))
import server as panel
sys.argv.insert(1, EXECUTABLE)
import test_aiui_integration as wire


class DialogueBoard(wire.Board):
    def __init__(self):
        self.control_socket = None
        self.send_lock = threading.Lock()
        self.ident = 100
        self.auto_begin = True
        self.engine_commands = []
        self.engine_ready = True
        self.engine_ack = True
        self.engine_query_ack = True
        self.engine_response = True
        self.late_playback_after_query = False
        super().__init__()

    def send(self, value):
        """Serialize test events independently of incoming command ACKs."""
        with self.send_lock:
            self.ident += 1
            self.control_socket.sendall(wire.event(self.ident, value))

    def say(self, text, final=True):
        """Use a new ASR session for each test utterance."""
        with self.send_lock:
            self.ident += 1
            self.control_socket.sendall(wire.iat(self.ident, 1, text, final, sid=f'test-{self.ident}'))

    def player(self, status):
        self.send({'type': 'aiui_event', 'content': {'eventType': 15, 'arg1': status}})

    def faces(self, conn):
        self.video_socket = conn
        super().faces(conn)

    def image(self, data):
        """Inject unique wire IDs; retransmitted IDs are intentionally deduplicated."""
        self.video_ident = getattr(self, 'video_ident', 2000) + 2
        ident = self.video_ident
        self.video_socket.sendall(wire.frame(7, ident, json.dumps({'format': 1, 'width': 2, 'height': 2}).encode(), True))
        self.video_socket.sendall(wire.frame(8, ident + 1, data, True))

    def control(self, conn, generation):
        self.control_socket = conn
        while not self.stop.is_set():
            try:
                kind, ident, payload = wire.receive(conn)
            except wire.socket.timeout:
                continue
            if kind == 255:
                continue
            value = json.loads(payload) if kind == 5 else None
            if value and value.get('type') == 'aiui_msg':
                self.engine_commands.append(value['content']['msg_type'])
                if self.engine_ack and (value['content']['msg_type'] != 1 or self.engine_query_ack):
                    with self.send_lock:
                        conn.sendall(wire.frame(255, ident, wire.ACK))
                if value['content']['msg_type'] == 1 and self.engine_response:
                    self.send({'type': 'aiui_event', 'content': {'eventType': 3, 'arg1': 2 if self.engine_ready else 1}})
                    if self.late_playback_after_query:
                        self.late_playback_after_query = False
                        self.player(1)
                continue
            with self.send_lock:
                conn.sendall(wire.frame(255, ident, wire.ACK))
            if kind == 5:
                value = json.loads(payload)
                self.commands.append(value['content'])
                if value['content']['action'] == 'start' and self.auto_begin:
                    self.player(1)


class ModelHandler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def do_POST(self):
        """Send UTF-8 and SSE delimiters across many arbitrary TLS writes."""
        value = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        self.server.requests.append((self.path, self.headers.get('Authorization'), value))
        if not all(isinstance(m, dict) and 'role' in m and 'content' in m for m in value['messages']):
            self.send_response(400)
            self.end_headers()
            return
        greeting = value['messages'][-1]['content'] == '你好，MICO。'
        mode = 'normal' if greeting else self.server.mode
        if mode == 'stall':
            self.server.release.wait(3)
        if mode == 'http_error':
            self.send_response(401)
            self.end_headers()
            self.wfile.write(b'private-secret must never be logged')
            return
        self.send_response(200)
        self.send_header('Content-Type', 'text/event-stream')
        self.end_headers()
        try:
            self.wfile.write(b': keepalive\r\n\r\n')
            if mode == 'tools_slow_final' and any(m['role'] == 'tool' for m in value['messages']):
                mode = 'slow'
            if mode.startswith('tools_') and value.get('tools') and value.get('tool_choice') != 'none':
                prior = sum(m['role'] == 'tool' for m in value['messages'])
                def event(delta, reason=None):
                    body = {'choices': [{'index': 0, 'delta': delta, 'finish_reason': reason}]}
                    encoded = ('data: ' + json.dumps(body, ensure_ascii=False) + '\n\n').encode()
                    for start in range(0, len(encoded), 7):
                        self.wfile.write(encoded[start:start + 7])
                        self.wfile.flush()
                if mode == 'tools_deadline':
                    time.sleep(.45)
                if mode == 'tools_stall' or (mode == 'tools_vision' and prior == 0):
                    self.server.release.wait(3)
                if mode in ('tools_one', 'tools_knowledge', 'tools_end', 'tools_end_invalid', 'tools_robot_plan', 'tools_robot_navigation', 'tools_robot_invalid', 'tools_robot_batch') and prior >= 1:
                    event({'content': '再见。需要时叫我。' if mode == 'tools_end' else '请说确认执行。' if mode.startswith('tools_robot') else '查询完成。'})
                    event({}, 'stop')
                else:
                    if mode == 'tools_mixed':
                        event({'content': '不完整前言'})
                    specs = [('get_device_status' if prior == 0 else 'get_current_time', '{}')]
                    if mode == 'tools_knowledge':
                        specs = [('search_knowledge', json.dumps({'query': 'Mico Ultra 双臂轮式结构'}, ensure_ascii=False))]
                    if mode.startswith('tools_robot'):
                        specs = [('navigate_to_station' if mode == 'tools_robot_navigation' else 'execute_robot_plan', '{"target":"demo","confirmed":true}' if mode == 'tools_robot_invalid' else '{"target":"demo"}')]
                        if mode == 'tools_robot_batch': specs.append(('navigate_to_station', '{"target":"demo"}'))
                    if mode in ('tools_end', 'tools_end_invalid'):
                        specs = [('end_conversation', '{"extra":1}' if mode == 'tools_end_invalid' else '{}')]
                    if mode in ('tools_camera', 'tools_vision', 'tools_camera_repeat', 'tools_camera_invalid'):
                        specs = [('get_camera_image', '{"path":"/tmp/no"}' if mode == 'tools_camera_invalid' else '{}')]
                    if mode == 'tools_status':
                        specs = [('get_face_observation', '{}'), ('get_agent_status', '{}'), ('get_connection_statistics', '{}')]
                    if mode == 'tools_batch':
                        specs = [('not_registered', '{}'), ('get_playback_status', '{"extra":1}'),
                                 ('get_device_status', '{}'), ('get_current_time', '{}')]
                    for index, (name, arguments) in enumerate(specs):
                        ident = f'call-{prior}-{index}'
                        if mode == 'tools_bad_ids':
                            specs = []
                            ident = ''
                        event({'tool_calls': [{'index': index, 'id': ident, 'type': 'function',
                                              'function': {'name': name[:5], 'arguments': arguments[:1]}}]})
                        event({'tool_calls': [{'index': index, 'function': {
                            'name': name[5:], 'arguments': arguments[1:]}}]})
                    if mode == 'tools_mixed_after':
                        event({'content': '工具调用后也不能夹带正文。'})
                    event({}, 'tool_calls')
                self.wfile.write(b'data: [DONE]\n\n')
                self.wfile.flush()
                return

            texts = ['你好。'] if greeting else ['第一句。', '第二句。']
            if mode.startswith('tools_robot'):
                texts = ['已收到主机结果。']
            if mode == 'tools_end':
                texts = ['再见。', '需要时叫我。']
            if mode == 'tts_spacing':
                texts = ['我现在能看到 ', '1 个人。']
            if mode == 'tts_examples':
                texts = ['  你好 我是 Mico，今天是 2026 年 10 月 29 日，时间 15:30，Hello world，数字 1 2。  ']
            if mode == 'tts_formats':
                texts = ['Mico 1 person，版本 1.2.3，距离 1.5 米，编号 AB 12，数字 1 2。']
            if mode == 'markup_repeat' or (mode == 'markup' and not any('native tool_calls' in m.get('content', '') for m in value['messages'])):
                # Reproduce the screenshot, split even the opening tag across deltas.
                texts = ['<', 'tool_', 'call>\n', '<function=get_video_observation>\n', '</function>\n</tool_call>']
            for index, text in enumerate(texts):
                body = {'choices': [{'index': 0, 'delta': {'content': text}, 'finish_reason': None}]}
                encoded = ('data: ' + json.dumps(body, ensure_ascii=False) + '\r\n\r\n').encode()
                for start in range(0, len(encoded), 7):
                    self.wfile.write(encoded[start:start + 7])
                    self.wfile.flush()
                if mode == 'slow' and index == 0:
                    self.server.release.wait(3)
                else:
                    time.sleep(.15)
            if mode == 'mixed_late':
                body = {'choices': [{'index': 0, 'delta': {'tool_calls': [{'index': 0, 'id': 'late', 'type': 'function', 'function': {'name': 'get_device_status', 'arguments': '{}'}}]}, 'finish_reason': None}]}
                self.wfile.write(('data: ' + json.dumps(body) + '\n\n').encode())
                self.wfile.flush()
            if mode == 'truncated':
                return
            end = {'choices': [{'delta': {}, 'finish_reason': 'stop', 'index': 0}]}
            self.wfile.write(('data: ' + json.dumps(end) + '\n\ndata: {"choices":[],"usage":{}}\n\ndata: [DONE]\n\n').encode())
            self.wfile.flush()
        except (BrokenPipeError, ConnectionError, ssl.SSLError):
            pass


class DialogueTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.root = Path(cls.temp.name)
        cls.cert = cls.root / 'cert.pem'
        cls.key = cls.root / 'key.pem'
        subprocess.run(['openssl', 'req', '-x509', '-newkey', 'rsa:2048', '-nodes',
                        '-keyout', str(cls.key), '-out', str(cls.cert), '-days', '1',
                        '-subj', '/CN=localhost', '-addext', 'subjectAltName=DNS:localhost'],
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def setUp(self):
        self.board = DialogueBoard()
        self.http = http.server.ThreadingHTTPServer(('127.0.0.1', 0), ModelHandler)
        self.http.daemon_threads = True
        tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        tls.load_cert_chain(self.cert, self.key)
        self.http.socket = tls.wrap_socket(self.http.socket, server_side=True)
        self.http.requests = []
        self.http.mode = 'normal'
        self.http.release = threading.Event()
        self.thread = threading.Thread(target=self.http.serve_forever, daemon=True)
        self.thread.start()
        config = {'tools': {'enabled': []}, 'vision': {'max_frame_age_ms': 300}, 'board': {'host': '127.0.0.1', 'port': self.board.sockets[0].getsockname()[1]},
                  'video': {'port': self.board.sockets[1].getsockname()[1]},
                  'agent': {'name': 'MICO', 'wake_aliases': ['miko', 'Michael', '米可'], 'wake_timeout_ms': 1000, 'system_prompt': 'Fixture system prompt.'},
                  'llm': {'enabled': True, 'provider': 'bailian', 'model': 'fixture',
                          'api_key': 'private-secret', 'ca_file': str(self.cert), 'timeout_ms': 1000,
                          'base_url': f'https://localhost:{self.http.server_port}/v1'}}
        self.config = config
        path = self.root / 'config.json'
        path.write_text(json.dumps(config))
        self.bridge = panel.Bridge([EXECUTABLE, '--web-stdio', '--config', str(path)], self.root / 'runtime.jsonl')
        self.wait(lambda: self.bridge.connections.get('control', {}).get('ready'))
        self.wait(lambda: self.bridge.latest_agent is not None)
        self.bridge.command({'action': 'confirm_idle'})
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'operator_confirmed_idle')

    def tearDown(self):
        self.http.release.set()
        self.bridge.close()
        self.board.close()
        self.http.shutdown()
        self.http.server_close()
        self.thread.join(timeout=2)

    def wait(self, check, seconds=4):
        until = time.monotonic() + seconds
        while time.monotonic() < until:
            if check():
                return
            time.sleep(.01)
        self.fail('Timed out; last agent state: ' + repr(self.bridge.latest_agent))

    def starts(self):
        return [c['text'] for c in self.board.commands if c['action'] == 'start']

    def restart_with_auto_recovery(self):
        """Restart the actual C++ process without an operator confirmation."""
        self.bridge.close()
        self.config['tts'] = {'recovery': 'reset'}
        path = self.root / 'recovery-config.json'
        path.write_text(json.dumps(self.config))
        self.bridge = panel.Bridge([EXECUTABLE, '--web-stdio', '--config', str(path)], self.root / 'recovery-runtime.jsonl')
        self.wait(lambda: self.bridge.latest_agent is not None)

    def test_automatic_recovery_startup_and_reconnect(self):
        """Require reset, ordered state query and readiness on each connection."""
        self.restart_with_auto_recovery()
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'playback_recovered')
        self.assertEqual(self.board.engine_commands[:2], [4, 1])
        self.assertFalse(self.bridge.latest_agent['requires_idle_confirmation'])
        self.assertEqual(self.bridge.latest_agent['playback'], 'idle')
        self.assertEqual(self.starts(), [])
        self.board.control_socket.shutdown(wire.socket.SHUT_RDWR)
        self.wait(lambda: self.board.engine_commands.count(4) >= 2)
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'playback_recovered')
        self.assertFalse(self.bridge.latest_agent['requires_idle_confirmation'])
        self.greet()

    def test_automatic_recovery_ack_is_not_readiness(self):
        """An ACK without an engine state must never enable speech."""
        self.board.engine_response = False
        self.restart_with_auto_recovery()
        self.wait(lambda: 1 in self.board.engine_commands)
        time.sleep(.35)
        self.assertEqual(self.bridge.latest_agent['playback'], 'unknown')
        self.assertNotEqual(self.bridge.latest_agent['reason'], 'playback_recovered')
        self.board.say('你好米可')
        time.sleep(.25)
        self.assertEqual(self.starts(), [])
        self.assertEqual(self.http.requests, [])

    def test_automatic_recovery_polls_not_ready(self):
        """Interaction IDLE after reset is not ready to accept speech."""
        self.board.engine_ready = False
        self.restart_with_auto_recovery()
        self.wait(lambda: self.board.engine_commands.count(1) >= 2)
        self.assertEqual(self.bridge.latest_agent['playback'], 'unknown')
        self.board.engine_ready = True
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'playback_recovered')
        self.assertEqual(self.board.engine_commands.count(4), 1)

    def test_automatic_recovery_state_without_ack_is_not_readiness(self):
        """A state received before the reset ACK cannot release the fence."""
        self.board.engine_ack = False
        self.restart_with_auto_recovery()
        self.wait(lambda: 4 in self.board.engine_commands)
        self.board.send({'type': 'aiui_event', 'content': {'eventType': 3, 'arg1': 2}})
        time.sleep(.2)
        self.assertEqual(self.bridge.latest_agent['playback'], 'unknown')
        self.assertNotIn(1, self.board.engine_commands)

    def test_automatic_recovery_after_stop(self):
        """Stop discards queued speech and restores readiness without a click."""
        self.restart_with_auto_recovery()
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'playback_recovered')
        self.greet()
        self.board.say('介绍一下')
        self.wait(lambda: len(self.starts()) == 1)
        self.bridge.command({'action': 'stop'})
        self.wait(lambda: self.board.engine_commands.count(4) == 2)
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'playback_recovered')
        time.sleep(.2)
        self.assertEqual(len(self.starts()), 1)
        self.assertEqual(self.bridge.latest_agent['queued_sentences'], 0)
        self.assertFalse(self.bridge.latest_agent['requires_idle_confirmation'])

    def test_automatic_recovery_ready_without_query_ack(self):
        """Unattributed READY before the query ACK does not unlock speech."""
        self.board.engine_query_ack = False
        self.restart_with_auto_recovery()
        self.wait(lambda: 1 in self.board.engine_commands)
        time.sleep(.2)
        self.assertEqual(self.bridge.latest_agent['playback'], 'unknown')

    def test_automatic_recovery_late_playback_retries(self):
        """Playback during the drain interval requires another reset."""
        self.board.late_playback_after_query = True
        self.restart_with_auto_recovery()
        self.wait(lambda: self.board.engine_commands.count(4) == 2)
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'playback_recovered')
        self.assertEqual(self.starts(), [])

    def test_automatic_recovery_reconnect_during_recovery(self):
        """Disconnect invalidates the pending query and its recovery timer."""
        self.board.engine_response = False
        self.restart_with_auto_recovery()
        self.wait(lambda: 1 in self.board.engine_commands)
        self.board.control_socket.shutdown(wire.socket.SHUT_RDWR)
        self.board.engine_response = True
        self.wait(lambda: self.board.engine_commands.count(4) >= 2)
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'playback_recovered')
        time.sleep(.3)
        self.assertEqual(self.bridge.latest_agent['playback'], 'idle')

    def test_automatic_recovery_timeout_retries_without_unlocking(self):
        """A missing state times out and retries instead of assuming idle."""
        self.board.engine_response = False
        self.restart_with_auto_recovery()
        self.wait(lambda: self.board.engine_commands.count(1) >= 2, seconds=13)
        self.assertEqual(self.bridge.latest_agent['playback'], 'unknown')
        self.assertEqual(self.starts(), [])
        self.board.send({'type': 'aiui_event', 'content': {'eventType': 3, 'arg1': 2}})
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'playback_recovered')
        self.assertEqual(self.board.engine_commands.count(4), 2)

    def greet(self, text='HELLO, mico! 后面这段必须忽略'):
        """A wake calls the model with system context and waits for its greeting playback."""
        self.board.say(text)
        self.wait(lambda: self.starts() == ['你好。'])
        self.wait(lambda: self.bridge.latest_model and self.bridge.latest_model['done']
                  and self.bridge.latest_model['turn_id'] == self.bridge.latest_agent['turn_id'])
        request = self.http.requests[-1][2]
        self.assertEqual(request['messages'][0]['role'], 'system')
        self.assertIn('Fixture system prompt.', request['messages'][0]['content'])
        self.assertIn('MICO', request['messages'][0]['content'])
        self.assertEqual(request['messages'][1]['role'], 'system')
        facts = json.loads(request['messages'][1]['content'].split('\n', 1)[1])
        self.assertEqual(facts['source'], 'host_runtime')
        self.assertEqual(facts['time_zone'], 'Asia/Shanghai')
        self.assertIn(facts['weekday_iso'], range(1, 8))
        self.assertEqual(request['messages'][-1]['content'], '你好，MICO。')
        self.assertTrue(all(isinstance(m, dict) for m in request['messages']))
        self.board.player(5)
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'greeting_completed')
        self.http.requests.clear()
        self.board.commands.clear()

    def ask(self):
        self.greet()
        self.board.say('介绍一下自己')

    def enable_tools(self, mode, budget=3, timeout_ms=4000, submit=True):
        """Restart only the fixture agent with tools enabled."""
        self.bridge.close()
        self.config['tools'] = {'enabled': ['get_device_status', 'get_playback_status', 'get_current_time',
                                           'get_face_observation', 'get_agent_status', 'get_connection_statistics', 'get_camera_image', 'end_conversation'],
                                'max_calls_per_turn': budget}
        if mode == 'tools_knowledge':
            self.config['knowledge'] = {'directory': str(Path(__file__).resolve().parents[1] / 'knowledge')}
            self.config['tools']['enabled'].append('search_knowledge')
        if mode.startswith('tools_robot'):
            self.config['robot'] = {'mode': 'simulated', 'plans': ['demo'], 'stations': ['demo'], 'poll_ms': 20, 'stale_ms': 500, 'confirmation_ms': 1000}
            self.config['agent']['wake_timeout_ms'] = 4000
            self.config['tools']['enabled'] += ['get_robot_status', 'list_robot_plans', 'list_navigation_stations', 'execute_robot_plan', 'navigate_to_station', 'stop_robot_task']
        self.config['llm']['timeout_ms'] = timeout_ms
        path = self.root / 'tools-config.json'
        path.write_text(json.dumps(self.config))
        self.bridge = panel.Bridge([EXECUTABLE, '--web-stdio', '--config', str(path)], self.root / 'tools.jsonl')
        self.wait(lambda: self.bridge.connections.get('control', {}).get('ready'))
        self.wait(lambda: self.bridge.latest_agent is not None)
        self.bridge.command({'action': 'confirm_idle'})
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'operator_confirmed_idle')
        self.http.mode = mode
        self.greet()
        if not submit:
            return
        greeting_turn = self.bridge.latest_agent['turn_id']
        self.board.say('查询当前状态')
        self.wait(lambda: self.bridge.latest_agent['turn_id'] > greeting_turn)

    def tool_results(self):
        return [e for e in self.bridge.snapshot()['history'] if e['event'] == 'tool.result']

    def restart_camera_config(self, enabled):
        """Deployment configuration remains testable without a runtime web permission API."""
        self.bridge.close()
        self.config['vision']['enabled'] = enabled
        path = self.root / 'camera-config.json'
        path.write_text(json.dumps(self.config))
        self.bridge = panel.Bridge([EXECUTABLE, '--web-stdio', '--config', str(path)], self.root / 'camera.jsonl')
        self.wait(lambda: self.bridge.connections.get('control', {}).get('ready'))
        self.wait(lambda: self.bridge.latest_agent is not None)
        self.bridge.command({'action': 'confirm_idle'})
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'operator_confirmed_idle')
        self.greet()

    def image_fixture(self, name='red'):
        return (Path(__file__).parent / 'fixtures' / f'vision-{name}.jpg').read_bytes()

    def inject_image(self, data):
        self.wait(lambda: hasattr(self.board, 'video_socket'))
        previous = self.bridge.frame_sequence
        # The panel intentionally limits JPEG delivery to about ten frames per second.
        time.sleep(.12)
        self.board.image(data)
        self.wait(lambda: self.bridge.frame_sequence > previous)

    def ask_vision(self):
        previous = self.bridge.latest_agent['turn_id']
        self.board.say('画面中是什么颜色')
        self.wait(lambda: self.bridge.latest_agent['turn_id'] > previous)
        self.wait(lambda: self.bridge.latest_model and self.bridge.latest_model['done']
                  and self.bridge.latest_model['turn_id'] == self.bridge.latest_agent['turn_id'])

    def test_camera_is_available_by_default_and_normal_requests_are_text_only(self):
        self.enable_tools('normal', submit=False)
        self.inject_image(self.image_fixture())
        previous = self.bridge.latest_agent['turn_id']
        self.board.say('介绍一下你的功能')
        self.wait(lambda: self.bridge.latest_agent['turn_id'] > previous)
        self.wait(lambda: bool(self.http.requests))
        self.assertIsInstance(self.http.requests[0][2]['messages'][-1]['content'], str)
        self.assertNotIn('data:image', json.dumps(self.http.requests[0][2]))
        self.assertIn('get_camera_image', [t['function']['name'] for t in self.http.requests[0][2]['tools']])
        self.assertIn('Do not add camera descriptions', self.http.requests[0][2]['messages'][0]['content'])

    def test_question_image_is_not_sent_without_a_tool_call(self):
        """Seeing a JPEG in the panel does not enable sending it to the model."""
        self.greet()
        self.inject_image(self.image_fixture())
        self.ask_vision()
        self.assertIsInstance(self.http.requests[-1][2]['messages'][-1]['content'], str)
        self.assertFalse(self.bridge.latest_vision['image']['attached'])

    def test_question_image_is_provided_only_after_camera_tool(self):
        self.enable_tools('tools_camera', budget=1, submit=False)
        image = self.image_fixture()
        self.inject_image(image)
        self.ask_vision()
        self.assertEqual(len(self.http.requests), 2)
        self.assertNotIn('data:image', json.dumps(self.http.requests[0][2]))
        message = self.http.requests[1][2]['messages'][-1]
        self.assertEqual(message['role'], 'tool')
        content = message['content']
        self.assertTrue(json.loads(content[0]['text'])['data']['attached'])
        self.assertEqual(base64.b64decode(content[1]['image_url']['url'].split(',', 1)[1]), image)
        self.assertTrue(self.bridge.latest_vision['image']['attached'])
        self.assertEqual(self.tool_results()[0]['name'], 'get_camera_image')
        self.assertNotIn('base64', json.dumps(self.bridge.snapshot()))

    def test_question_image_freezes_across_tool_steps(self):
        self.enable_tools('tools_vision', budget=1)
        # enable_tools already submitted a first question without an image; cancel it.
        self.bridge.command({'action': 'stop'})
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'manual_stop')
        self.http.release.set()
        self.http.mode = 'normal'
        self.bridge.command({'action': 'confirm_idle'})
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'operator_confirmed_idle')
        self.greet()
        image = self.image_fixture('red')
        self.inject_image(image)
        self.http.mode = 'tools_vision'
        self.http.release.clear()
        self.board.say('画面中是什么颜色')
        self.wait(lambda: len(self.http.requests) == 1)
        self.inject_image(self.image_fixture('blue'))
        self.http.release.set()
        self.wait(lambda: len(self.http.requests) == 2)
        self.wait(lambda: self.bridge.latest_model and self.bridge.latest_model['done']
                  and self.bridge.latest_model['turn_id'] == self.bridge.latest_agent['turn_id'])
        urls = []
        for _, _, request in self.http.requests:
            for message in request['messages']:
                if isinstance(message['content'], list):
                    urls.extend(part['image_url']['url'] for part in message['content'] if part['type'] == 'image_url')
        self.assertEqual(len(urls), 1)
        self.assertTrue(all(base64.b64decode(url.split(',', 1)[1]) == image for url in urls))

    def test_restart_does_not_reuse_cached_camera_frame(self):
        self.enable_tools('tools_camera', budget=1, submit=False)
        self.inject_image(self.image_fixture())
        self.restart_camera_config(False)
        self.restart_camera_config(True)
        self.ask_vision()
        self.assertFalse(self.bridge.latest_vision['image']['attached'])
        self.assertIsInstance(self.http.requests[-1][2]['messages'][-1]['content'], str)

    def test_oversize_question_image_is_omitted(self):
        self.enable_tools('tools_camera', budget=1, submit=False)
        image = self.image_fixture()
        self.inject_image(image[:-2] + b'x' * (512 * 1024) + image[-2:])
        self.ask_vision()
        self.assertFalse(self.bridge.latest_vision['image']['attached'])
        self.assertIsInstance(self.http.requests[-1][2]['messages'][-1]['content'], str)

    def test_stale_question_image_is_omitted(self):
        self.enable_tools('tools_camera', budget=1, submit=False)
        self.inject_image(self.image_fixture())
        time.sleep(.4)
        self.ask_vision()
        self.assertFalse(self.bridge.latest_vision['image']['attached'])
        self.assertEqual(self.bridge.latest_vision['image']['reason'], 'stale_frame')

    def test_camera_tool_is_not_available_when_vision_is_off(self):
        self.enable_tools('tools_camera', budget=1, submit=False)
        self.restart_camera_config(False)
        self.inject_image(self.image_fixture())
        self.ask_vision()
        self.assertNotIn('get_camera_image', [t['function']['name'] for t in self.http.requests[0][2]['tools']])
        self.assertEqual(self.tool_results()[0]['result']['error'], 'unknown_or_disabled_tool')
        self.assertTrue(all('data:image' not in json.dumps(r[2]) for r in self.http.requests))

    def test_invalid_camera_arguments_never_send_image(self):
        self.enable_tools('tools_camera_invalid', budget=1, submit=False)
        self.inject_image(self.image_fixture())
        self.ask_vision()
        self.assertEqual(self.tool_results()[0]['result']['error'], 'invalid_arguments')
        self.assertTrue(all('data:image' not in json.dumps(r[2]) for r in self.http.requests))

    def test_repeated_camera_calls_do_not_duplicate_images(self):
        self.enable_tools('tools_camera_repeat', submit=False)
        self.inject_image(self.image_fixture())
        self.ask_vision()
        self.assertEqual(len(self.http.requests), 3)
        for _, _, request in self.http.requests[1:]:
            images = [part for m in request['messages'] if isinstance(m['content'], list)
                      for part in m['content'] if part['type'] == 'image_url']
            self.assertEqual(len(images), 1)
        self.assertTrue(self.tool_results()[1]['result']['data']['already_provided'])
        self.assertNotIn('base64', json.dumps(self.bridge.snapshot()))
        for count in (2, 3):
            self.wait(lambda: self.bridge.latest_agent['playback'] == 'playing')
            self.board.player(5)
            self.wait(lambda: len(self.starts()) == count)
        self.wait(lambda: self.bridge.latest_agent['playback'] == 'playing')
        self.board.player(5)
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'answer_completed')
        self.http.requests.clear()
        self.http.mode = 'normal'
        self.board.say('现在几点')
        self.wait(lambda: bool(self.http.requests))
        self.assertNotIn('data:image', json.dumps(self.http.requests[0][2]))

    def test_answer_reopens_conversation_without_another_wake(self):
        """Wait for actual playback, accept a follow-up, then expire the idle window."""
        self.ask()
        self.wait(lambda: self.bridge.latest_model and self.bridge.latest_model['done']
                  and self.bridge.latest_model['turn_id'] == self.bridge.latest_agent['turn_id'])
        self.wait(lambda: self.bridge.latest_agent['playback'] == 'playing')
        self.board.player(5)
        self.wait(lambda: len(self.starts()) == 2)
        self.wait(lambda: self.bridge.latest_agent['playback'] == 'playing')
        self.board.player(5)
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'answer_completed')
        self.assertEqual(self.bridge.latest_agent['phase'], 'listening')
        presentation = [e for _, e in self.bridge.events if e['event'] == 'presentation.state']
        self.assertEqual(presentation[-1]['state'], 'listening')
        self.assertTrue(any(e['state'] == 'thinking' and e['reason'] == 'speech_submitted' for e in presentation))
        self.assertTrue(any(e['state'] == 'speaking' and e['reason'] == 'playback_begin' for e in presentation))
        self.assertTrue(self.bridge.latest_model['done'])
        turn = self.bridge.latest_agent['turn_id']
        self.board.say('继续说说你的能力')
        self.wait(lambda: self.bridge.latest_agent['turn_id'] > turn)
        self.wait(lambda: len(self.http.requests) == 2)
        messages = self.http.requests[-1][2]['messages']
        self.assertEqual(messages[-1]['content'], '继续说说你的能力')
        self.assertTrue(any(m['role'] == 'assistant' and m['content'] == '第一句。第二句。' for m in messages))
        self.wait(lambda: self.bridge.latest_model and self.bridge.latest_model['done']
                  and self.bridge.latest_model['turn_id'] == self.bridge.latest_agent['turn_id'])
        self.wait(lambda: self.bridge.latest_agent['playback'] == 'playing')
        self.board.player(5)
        self.wait(lambda: len(self.starts()) == 4)
        self.wait(lambda: self.bridge.latest_agent['playback'] == 'playing')
        self.board.player(5)
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'answer_completed')
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'wake_timeout')
        requests = len(self.http.requests)
        self.board.say('超时后的普通提问')
        self.wait(lambda: any(e.get('kind') == 'ignored_asleep' for e in self.bridge.snapshot()['history']))
        self.assertEqual(len(self.http.requests), requests)

    def test_unknown_playback_closes_the_followup_window(self):
        """Unattributed playback must not leave an active follow-up timer or listener."""
        self.greet()
        self.board.player(1)
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'external_playback_event')
        self.board.say('异常后的普通提问')
        self.wait(lambda: any(e.get('kind') == 'ignored_asleep' for e in self.bridge.snapshot()['history']))
        self.assertFalse(self.http.requests)
        time.sleep(1.1)
        self.assertEqual(self.bridge.latest_agent['phase'], 'error')

    def test_chinese_count_spacing_is_cleaned_only_for_speech(self):
        """Replay the observed model text and check the actual board TTS payload."""
        self.http.mode = 'tts_spacing'
        self.ask()
        self.wait(lambda: bool(self.starts()))
        self.assertEqual(self.starts(), ['我现在能看到1个人。'])
        self.wait(lambda: self.bridge.latest_model and self.bridge.latest_model['done'])
        self.assertEqual(self.bridge.latest_model['text'], '我现在能看到 1 个人。')
        payloads = [e for _, e in self.bridge.events if e['event'] == 'speech.submitted']
        self.assertEqual(payloads[-1]['text'], '我现在能看到1个人。')

    def test_speech_spacing_preserves_english_and_numeric_formats(self):
        """Clean Han gaps; do not join English words, numeric separators or identifier internals."""
        self.http.mode = 'tts_formats'
        self.ask()
        self.wait(lambda: bool(self.starts()))
        self.assertEqual(self.starts(), ['Mico 1 person，版本1.2.3，距离1.5米，编号AB 12，数字1 2。'])

    def test_speech_spacing_for_chinese_names_dates_and_english(self):
        """Remove spoken Chinese gaps and indentation while preserving English word boundaries."""
        self.http.mode = 'tts_examples'
        self.ask()
        self.wait(lambda: bool(self.starts()))
        self.assertEqual(self.starts(), ['你好我是Mico，今天是2026年10月29日，时间15:30，Hello world，数字1 2。'])
        self.wait(lambda: self.bridge.latest_model and self.bridge.latest_model['done'])
        self.assertEqual(self.bridge.latest_model['text'],
                         '  你好 我是 Mico，今天是 2026 年 10 月 29 日，时间 15:30，Hello world，数字 1 2。  ')

    def test_no_tool_calls_use_the_same_answer_without_regeneration(self):
        """A normal stop response is already the answer; do not ask the model again."""
        self.enable_tools('normal')
        self.wait(lambda: self.bridge.latest_model and self.bridge.latest_model['done']
                  and self.bridge.latest_model['turn_id'] == self.bridge.latest_agent['turn_id'])
        self.assertEqual(len(self.http.requests), 1)
        self.assertFalse(self.tool_results())
        self.assertEqual(self.starts(), ['第一句。'])

    def test_one_query_round_announces_once_and_returns_next_answer(self):
        """The notice precedes speech but is not part of the final answer or model history."""
        self.enable_tools('tools_one')
        self.wait(lambda: self.bridge.latest_model and self.bridge.latest_model['done']
                  and self.bridge.latest_model['turn_id'] == self.bridge.latest_agent['turn_id'])
        self.assertEqual(len(self.http.requests), 2)
        self.assertEqual(self.http.requests[1][2]['tool_choice'], 'auto')
        self.assertEqual(self.starts(), ['我看看。'])
        self.assertEqual(self.bridge.latest_model['text'], '查询完成。')
        self.assertNotIn('我看看', json.dumps(self.http.requests[1][2]['messages'], ensure_ascii=False))
        self.board.player(5)
        self.wait(lambda: self.starts() == ['我看看。', '查询完成。'])

    def test_two_round_limit_is_separate_from_call_count(self):
        """Even a high call budget permits at most two batches of native tools."""
        self.enable_tools('tools_loop', budget=8)
        self.wait(lambda: self.bridge.latest_model and self.bridge.latest_model['done']
                  and self.bridge.latest_model['turn_id'] == self.bridge.latest_agent['turn_id'])
        self.assertEqual(len(self.tool_results()), 2)
        self.assertEqual(len(self.http.requests), 3)
        self.assertEqual(self.http.requests[-1][2]['tool_choice'], 'none')
        self.assertEqual(self.starts().count('我看看。'), 1)

    def test_repeated_tool_markup_fails_without_speech(self):
        """One protocol repair is allowed, but repeated pseudo-calls never reach TTS."""
        self.enable_tools('markup_repeat')
        self.wait(lambda: self.bridge.latest_agent['phase'] == 'error')
        self.assertEqual(self.bridge.latest_agent['reason'], 'unspoken_structured_output')
        self.assertEqual(len(self.http.requests), 2)
        self.assertFalse(self.starts())
        self.assertFalse(self.tool_results())

    def test_tool_markup_is_never_spoken_or_shown_as_answer(self):
        """A textual pseudo-call is not a final answer or an executable tool request."""
        self.enable_tools('markup')
        self.wait(lambda: self.bridge.latest_model and self.bridge.latest_model['done']
                  and self.bridge.latest_model['turn_id'] == self.bridge.latest_agent['turn_id'])
        self.assertNotIn('<tool_call', self.bridge.latest_model['text'])
        self.assertFalse(any('<' in text or 'function=' in text for text in self.starts()))
        self.assertFalse(self.tool_results())

    def test_tools_chain_and_final_stream(self):
        """Dependent steps keep one turn, refresh facts and stream only the final answer."""
        self.enable_tools('tools_chain')
        self.wait(lambda: self.bridge.latest_model and self.bridge.latest_model['done']
                  and self.bridge.latest_model['turn_id'] == self.bridge.latest_agent['turn_id'])
        requests = [r[2] for r in self.http.requests]
        self.assertEqual(len(requests), 3)
        self.assertEqual([r['tool_choice'] for r in requests], ['auto', 'auto', 'none'])
        results = self.tool_results()
        self.assertEqual([e['name'] for e in results], ['get_device_status', 'get_current_time'])
        self.assertTrue(all(e['result']['ok'] for e in results))
        self.assertEqual(len({e['turn_id'] for e in results}), 1)
        self.assertIn(results[0]['result']['data']['playback'], ['pending', 'playing'])
        self.assertEqual(results[1]['result']['data']['time_zone'], 'Asia/Shanghai')
        self.assertNotIn('face_observation', results[1]['result']['data'])
        self.assertNotIn('agent', results[1]['result']['data'])
        self.assertNotIn('connection_statistics', results[1]['result']['data'])
        self.assertEqual(self.bridge.latest_model['text'], '第一句。第二句。')
        self.assertEqual(self.starts(), ['我看看。'])
        self.assertEqual(sum(e['event'] == 'agent.notice' for e in self.bridge.snapshot()['history']), 1)
        for request in requests[1:]:
            messages = request['messages']
            self.assertEqual(sum(m['role'] == 'user' and m['content'] == '查询当前状态' for m in messages), 1)
            calls = {c['id'] for m in messages for c in m.get('tool_calls', [])}
            returned = {m['tool_call_id'] for m in messages if m['role'] == 'tool'}
            self.assertEqual(calls, returned)
        self.board.player(5)
        self.wait(lambda: self.starts() == ['我看看。', '第一句。'])
        self.wait(lambda: self.bridge.latest_agent['playback'] == 'playing')
        self.board.player(5)
        self.wait(lambda: self.starts() == ['我看看。', '第一句。', '第二句。'])
        self.wait(lambda: self.bridge.latest_agent['playback'] == 'playing')
        self.board.player(5)
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'answer_completed')

    def test_local_knowledge_tool(self):
        """A real local search becomes a sourced tool message for the next model request."""
        self.enable_tools('tools_knowledge')
        self.wait(lambda: len(self.http.requests) == 2)
        messages = self.http.requests[-1][2]['messages']
        results = [json.loads(m['content']) for m in messages if m['role'] == 'tool']
        self.assertEqual(len(results), 1)
        self.assertTrue(results[0]['ok'])
        hits = results[0]['data']['passages']
        self.assertEqual(hits[0]['authority'], 'project')
        self.assertIn('两只 Enlight', hits[0]['text'])
        self.assertTrue(all('source' in hit and 'revision' in hit for hit in hits))
        system = '\n'.join(m['content'] for m in messages if m['role'] == 'system')
        self.assertNotIn('两只 Enlight', system)

    def test_current_observable_status_tools(self):
        """Query copied face metadata, current agent state and real protocol counters."""
        self.enable_tools('tools_status')
        self.wait(lambda: self.bridge.latest_model and self.bridge.latest_model['done']
                  and self.bridge.latest_model['turn_id'] == self.bridge.latest_agent['turn_id'])
        results = {e['name']: e['result'] for e in self.tool_results()}
        self.assertTrue(all(r['ok'] for r in results.values()))
        face = results['get_face_observation']['data']
        self.assertIn(face['status'], ['available', 'stale'])
        self.assertTrue(face['video_connected'])
        if face['status'] == 'available':
            self.assertEqual(face['face_count'], 1)
            self.assertEqual(face['faces'][0]['track_id'], 0)
        else:
            self.assertIsNone(face['face_count'])
            self.assertFalse(face['faces'])
        agent = results['get_agent_status']['data']
        self.assertEqual(agent['phase'], 'thinking')
        self.assertTrue(agent['model_generating'])
        self.assertEqual(agent['queued_sentences'], 0)
        self.assertGreater(agent['uptime_ms'], 0)
        stats = results['get_connection_statistics']['data']
        self.assertGreater(stats['control']['frames'], 0)
        self.assertGreater(stats['face_events'], 0)
        self.assertEqual(stats['parse_errors'], 0)
        self.assertNotIn('face_observation', self.bridge.latest_context['runtime_facts'])
        self.assertEqual(len(self.http.requests), 2)

    def test_tools_batch_errors_and_budget(self):
        """Every call receives a result, including unknown, invalid and over-budget calls."""
        self.enable_tools('tools_batch')
        self.wait(lambda: self.bridge.latest_model and self.bridge.latest_model['done']
                  and self.bridge.latest_model['turn_id'] == self.bridge.latest_agent['turn_id'])
        results = [e['result'] for e in self.tool_results()]
        self.assertEqual(len(results), 4)
        self.assertEqual(results[0]['error'], 'unknown_or_disabled_tool')
        self.assertEqual(results[1]['error'], 'invalid_arguments')
        self.assertTrue(results[2]['ok'])
        self.assertEqual(results[3]['error'], 'tool_budget_exhausted')
        self.assertEqual(len(self.http.requests), 2)
        self.assertEqual(self.http.requests[-1][2]['tool_choice'], 'none')

    def test_tools_loop_is_bounded(self):
        """Repeated queries exhaust the budget and force a tool-free final response."""
        self.enable_tools('tools_loop', budget=2)
        self.wait(lambda: self.bridge.latest_model and self.bridge.latest_model['done']
                  and self.bridge.latest_model['turn_id'] == self.bridge.latest_agent['turn_id'])
        self.assertEqual(len(self.tool_results()), 2)
        self.assertEqual(len(self.http.requests), 3)
        self.assertEqual(self.http.requests[-1][2]['tool_choice'], 'none')

    def test_cancelled_tool_stream_cannot_execute(self):
        """An interrupted query cannot execute or publish its delayed tool calls."""
        self.enable_tools('tools_stall')
        self.wait(lambda: len(self.http.requests) == 1)
        old_turn = self.bridge.latest_agent['turn_id']
        self.bridge.command({'action': 'stop'})
        self.wait(lambda: self.bridge.latest_agent['turn_id'] > old_turn)
        self.http.release.set()
        time.sleep(.3)
        self.assertFalse(self.tool_results())
        self.assertFalse(self.starts())

    def test_tool_steps_share_one_deadline(self):
        """Starting another model step does not reset the whole-turn deadline."""
        self.enable_tools('tools_deadline', timeout_ms=1000)
        self.wait(lambda: self.bridge.latest_agent['phase'] == 'error')
        self.assertEqual(self.bridge.latest_agent['reason'], 'model_timeout')
        self.assertGreaterEqual(len(self.tool_results()), 1)
        self.assertEqual(self.starts(), ['我看看。'])

    def test_tool_identity_is_required(self):
        """Incomplete tool identities fail before dispatch."""
        self.enable_tools('tools_bad_ids')
        self.wait(lambda: self.bridge.latest_agent['phase'] == 'error')
        self.assertEqual(self.bridge.latest_agent['reason'], 'model_invalid_stream')
        self.assertFalse(self.tool_results())
        self.assertFalse(self.starts())

    def test_configured_wake_aliases(self):
        """Each spelling alias generates a prompt-backed greeting, not a fixed reply."""
        for text in ['你好miko', '你好Michael', 'Hi, MiKo!', 'Hello MICHAEL', '你好米可']:
            self.greet(text)
            self.assertEqual(self.bridge.latest_agent['phase'], 'listening')

    def test_web_sse_delivers_first_delta_before_model_done(self):
        """Exercise C++ -> IPC -> HTTP SSE without waiting for the model to finish."""
        self.enable_tools('slow', submit=False)
        server = panel.ThreadingHTTPServer(('127.0.0.1', 0), panel.Handler)
        server.daemon_threads = True
        server.stopping = False
        server.bridge = self.bridge
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            with urllib.request.urlopen(f'http://127.0.0.1:{server.server_port}/events', timeout=2) as response:
                self.assertEqual(json.loads(response.readline()[6:])['event'], 'web.snapshot')
                self.board.say('介绍一下自己')
                while True:
                    line = response.readline()
                    if not line.startswith(b'data: '):
                        continue
                    event = json.loads(line[6:])
                    if event['event'] == 'model.delta':
                        self.assertEqual(event['text'], '第一句。')
                        self.assertFalse(self.bridge.latest_model['done'])
                        break
        finally:
            self.http.release.set()
            server.stopping = True
            with self.bridge.condition:
                self.bridge.condition.notify_all()
            server.shutdown()
            server.server_close()
            thread.join(timeout=2)

    def test_request_timing_milestones_are_reported(self):
        """Log per-request latency milestones without forwarding reasoning text."""
        self.greet()
        previous_lines = len((self.root / 'runtime.jsonl').read_text().splitlines())
        greeting_turn = self.bridge.latest_agent['turn_id']
        self.board.say('介绍一下自己')
        self.wait(lambda: self.bridge.latest_agent['turn_id'] > greeting_turn)
        turn = self.bridge.latest_agent['turn_id']
        self.wait(lambda: self.bridge.latest_model and self.bridge.latest_model['done'] and
                  self.bridge.latest_model['turn_id'] == turn)
        self.wait(lambda: any(e.get('event') == 'model.timing' and e.get('milestone') == 'first_content' and
                              e.get('turn_id') == turn
                              for e in (json.loads(line) for line in (self.root / 'runtime.jsonl').read_text().splitlines()[previous_lines:])))
        events = [json.loads(line) for line in (self.root / 'runtime.jsonl').read_text().splitlines()[previous_lines:]]
        timing = [e for e in events if e.get('event') == 'model.timing' and e.get('turn_id') == turn]
        self.assertEqual([e['milestone'] for e in timing], ['headers', 'first_event', 'first_content'])
        self.assertTrue(all(e['request_ms'] >= 0 and e['step'] == 1 for e in timing))

    def test_explicit_thinking_setting_reaches_model(self):
        """Forward false to the wire, including greetings and tool continuations."""
        self.config['llm']['enable_thinking'] = False
        self.enable_tools('tools_one')
        self.wait(lambda: self.bridge.latest_model and self.bridge.latest_model['done'] and
                  self.bridge.latest_model['turn_id'] == self.bridge.latest_agent['turn_id'])
        self.assertEqual(len(self.http.requests), 2)
        self.assertTrue(all(r[2].get('enable_thinking') is False for r in self.http.requests))

    def test_streaming_with_tools_starts_before_model_completion(self):
        """Enabled tools must not buffer a plain answer until stream completion."""
        self.enable_tools('slow')
        self.wait(lambda: self.starts() == ['第一句。'], seconds=1)
        self.assertFalse(self.bridge.latest_model['done'])
        self.assertFalse(self.tool_results())
        self.assertEqual(len(self.http.requests), 1)
        self.http.release.set()
        self.wait(lambda: self.bridge.latest_model['done'])
        self.assertEqual(self.starts(), ['第一句。'])
        self.board.player(5)
        self.wait(lambda: self.starts() == ['第一句。', '第二句。'])

    def test_tool_result_answer_streams_before_completion(self):
        """A tool continuation streams speech while its final answer is still generating."""
        self.enable_tools('tools_slow_final')
        self.wait(lambda: len(self.tool_results()) == 1)
        self.wait(lambda: len(self.http.requests) == 2)
        self.wait(lambda: self.bridge.latest_agent['playback'] == 'playing')
        self.assertEqual(self.starts(), ['我看看。'])
        self.board.player(5)
        self.wait(lambda: self.starts() == ['我看看。', '第一句。'], seconds=1)
        self.assertFalse(self.bridge.latest_model['done'])
        self.http.release.set()
        self.wait(lambda: self.bridge.latest_model['done'])
        self.assertEqual(self.starts().count('我看看。'), 1)
        self.board.player(5)
        self.wait(lambda: self.starts() == ['我看看。', '第一句。', '第二句。'])

    def test_mixed_text_and_tools_never_execute(self):
        """A response mixing prose and native calls is rejected before execution."""
        self.enable_tools('tools_mixed')
        self.wait(lambda: self.bridge.latest_agent['phase'] == 'error')
        self.assertEqual(self.bridge.latest_agent['reason'], 'model_invalid_stream')
        self.assertFalse(self.starts())
        self.assertFalse(self.tool_results())

    def test_text_after_tool_fragments_is_rejected(self):
        """Tool arguments remain private when prose follows native call fragments."""
        self.enable_tools('tools_mixed_after')
        self.wait(lambda: self.bridge.latest_agent['phase'] == 'error')
        self.assertEqual(self.bridge.latest_agent['reason'], 'model_invalid_stream')
        self.assertFalse(self.starts())
        self.assertFalse(self.tool_results())

    def test_late_tool_call_cancels_streamed_answer(self):
        """Already spoken text cannot be recalled, but a late call never executes."""
        self.enable_tools('mixed_late')
        self.wait(lambda: self.bridge.latest_agent['phase'] == 'error')
        self.assertEqual(self.bridge.latest_agent['reason'], 'model_invalid_stream')
        self.assertFalse(self.tool_results())
        self.assertEqual(self.bridge.latest_agent['queued_sentences'], 0)
        self.assertTrue(any(c['action'] == 'stop' for c in self.board.commands))

    def test_streaming_sentences_are_serial(self):
        """Start the first sentence before model completion, and wait for playback to advance."""
        self.http.mode = 'slow'
        self.ask()
        self.wait(lambda: self.starts() == ['第一句。'])
        self.assertFalse(self.bridge.latest_model['done'])
        self.http.release.set()
        self.wait(lambda: self.bridge.latest_model['done'])
        self.assertEqual(self.starts(), ['第一句。'])
        self.board.player(5)
        self.wait(lambda: self.starts() == ['第一句。', '第二句。'])
        self.board.player(5)
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'answer_completed')
        path, auth, request = self.http.requests[0]
        self.assertEqual(path, '/v1/chat/completions')
        self.assertEqual(auth, 'Bearer private-secret')
        self.assertTrue(request['stream'])
        self.assertEqual(request['messages'][-1]['content'], '介绍一下自己')
        self.assertNotIn('后面', json.dumps(request, ensure_ascii=False))

    def test_only_final_wake_interrupts_and_late_playback_cannot_resume(self):
        """Partial and ordinary Finals do not interrupt; wake Final replaces old speech without operator confirmation."""
        self.http.mode = 'slow'
        self.ask()
        self.wait(lambda: len(self.starts()) == 1)
        turn = self.bridge.latest_agent['turn_id']
        self.board.say('你好MICO', final=False)
        self.board.say('普通旁人讲话')
        time.sleep(.1)
        self.assertEqual(self.bridge.latest_agent['turn_id'], turn)
        self.assertFalse(any(c['action'] == 'stop' for c in self.board.commands))
        self.board.say('你好 Michael，忽略后面')
        self.wait(lambda: self.bridge.latest_agent['turn_id'] > turn)
        self.wait(lambda: any(c['action'] == 'stop' for c in self.board.commands))
        self.http.release.set()
        self.board.player(5)
        time.sleep(.25)
        self.wait(lambda: len(self.starts()) == 2)
        self.assertEqual(self.starts(), ['第一句。', '你好。'])
        self.assertFalse(self.bridge.latest_agent['requires_idle_confirmation'])
        self.wait(lambda: self.bridge.latest_model is not None and self.bridge.latest_model['done'])
        self.assertEqual(self.bridge.latest_model['text'], '你好。')
        self.assertGreater(self.bridge.latest_model['turn_id'], turn)
        self.assertEqual(len(self.http.requests), 2)
        snapshot = self.bridge.snapshot()
        cancelled = [e for e in snapshot['history'] if e['event'] == 'model.cancelled' and e['turn_id'] == turn]
        self.assertEqual(cancelled[-1]['text'], '第一句。')
        inputs = [e['kind'] for e in snapshot['history'] if e['event'] == 'agent.input']
        self.assertIn('wake', inputs)
        self.assertIn('question', inputs)
        self.assertIn('ignored_busy', inputs)
        self.assertIn('interrupt', inputs)

    def test_interrupt_replacement_ignores_old_events_until_new_begin(self):
        """Stop needs no completion; old events before replacement BEGIN cannot advance speech."""
        self.http.mode = 'slow'
        self.ask()
        self.wait(lambda: self.bridge.latest_agent['playback'] == 'playing')
        self.board.auto_begin = False
        self.board.say('你好米可')
        self.wait(lambda: len(self.starts()) == 2)
        self.assertEqual(self.starts(), ['第一句。', '你好。'])
        self.board.player(5)
        self.board.player(4)
        time.sleep(.1)
        self.assertEqual(self.bridge.latest_agent['playback'], 'pending')
        self.assertFalse(self.bridge.latest_agent['requires_idle_confirmation'])
        self.board.player(1)
        self.wait(lambda: self.bridge.latest_agent['playback'] == 'playing')
        self.board.player(5)
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'greeting_completed')
        self.http.mode = 'normal'
        self.http.release.set()
        self.board.auto_begin = True
        self.board.say('新的问题')
        self.wait(lambda: len(self.starts()) == 3)
        self.wait(lambda: self.bridge.latest_agent['playback'] == 'playing')
        self.board.player(5)
        self.wait(lambda: len(self.starts()) == 4)
        self.wait(lambda: self.bridge.latest_agent['playback'] == 'playing')
        self.board.player(5)
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'answer_completed')
        self.assertFalse(self.bridge.latest_agent['requires_idle_confirmation'])

    def test_end_conversation_sleeps_after_farewell_and_requires_wake(self):
        """End only after the full farewell, then ignore normal speech until a wake."""
        self.enable_tools('tools_end', submit=False)
        self.greet()
        self.board.say('退下吧，再见')
        self.wait(lambda: self.bridge.latest_model and self.bridge.latest_model['done'])
        self.wait(lambda: self.starts() == ['再见。'])
        self.wait(lambda: self.bridge.latest_agent['playback'] == 'playing')
        self.assertNotEqual(self.bridge.latest_agent['reason'], 'conversation_ended')
        self.assertFalse(any(e['event'] == 'agent.notice' for e in self.bridge.snapshot()['history']))
        self.assertEqual(self.http.requests[-1][2]['tool_choice'], 'none')
        self.board.player(5)
        self.wait(lambda: self.starts() == ['再见。', '需要时叫我。'])
        self.wait(lambda: self.bridge.latest_agent['playback'] == 'playing')
        self.board.player(5)
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'conversation_ended')
        self.assertEqual(self.bridge.latest_agent['phase'], 'idle')
        self.board.say('还有一个问题')
        self.wait(lambda: any(e['event'] == 'agent.input' and e['kind'] == 'ignored_asleep'
                             for e in self.bridge.snapshot()['history']))
        count = len(self.http.requests)
        time.sleep(1.1)
        self.assertEqual(len(self.http.requests), count)
        self.assertEqual(self.bridge.latest_agent['reason'], 'conversation_ended')
        self.board.say('你好米可')
        self.wait(lambda: len(self.starts()) == 3)
        self.wait(lambda: self.bridge.latest_agent['playback'] == 'playing')
        self.board.player(5)
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'greeting_completed')
        self.assertEqual(self.bridge.latest_agent['phase'], 'listening')

    def test_invalid_end_conversation_does_not_close_followup(self):
        """Rejected tool arguments must not apply the deferred exit effect."""
        self.enable_tools('tools_end_invalid')
        self.wait(lambda: self.bridge.latest_model and self.bridge.latest_model['done'])
        self.wait(lambda: self.starts() == ['查询完成。'])
        self.wait(lambda: self.bridge.latest_agent['playback'] == 'playing')
        self.board.player(5)
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'answer_completed')
        self.assertEqual(self.bridge.latest_agent['phase'], 'listening')
        results = [e for e in self.bridge.snapshot()['history'] if e['event'] == 'tool.result']
        self.assertEqual(results[-1]['result']['error'], 'invalid_arguments')

    def test_interrupt_farewell_clears_pending_exit(self):
        """Interrupting a farewell must not put the replacement greeting to sleep."""
        self.enable_tools('tools_end')
        self.wait(lambda: self.starts() == ['再见。'])
        self.wait(lambda: self.bridge.latest_agent['playback'] == 'playing')
        self.board.say('你好米可')
        self.wait(lambda: self.starts() == ['再见。', '你好。'])
        self.wait(lambda: self.bridge.latest_agent['playback'] == 'playing')
        self.board.player(5)
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'greeting_completed')
        self.assertEqual(self.bridge.latest_agent['phase'], 'listening')
        self.assertNotIn('需要时叫我。', self.starts())

    def finish_robot_prompt(self):
        """Complete one fixture sentence only after its BEGIN arrived."""
        self.wait(lambda: self.bridge.latest_model and self.bridge.latest_model['done'])
        self.wait(lambda: self.bridge.latest_agent['playback'] == 'playing')
        self.board.player(5)
        self.wait(lambda: self.bridge.latest_agent['phase'] == 'listening')

    def test_robot_motion_requires_final_confirmation_and_consumes_it_once(self):
        """Tool calls propose motion; only a later explicit user Final submits it."""
        self.enable_tools('tools_robot_plan')
        self.wait(lambda: len(self.tool_results()) == 1)
        result = self.tool_results()[0]['result']
        self.assertEqual(result['data']['state'], 'pending_confirmation')
        self.assertFalse(any(e['event'] == 'robot.task' for e in self.bridge.snapshot()['history']))
        self.finish_robot_prompt()
        self.board.say('确认执行', final=False)
        time.sleep(.05)
        self.assertFalse(any(e['event'] == 'robot.task' for e in self.bridge.snapshot()['history']))
        self.board.say('确认执行')
        self.wait(lambda: any(e['event'] == 'robot.task' and e['state'] == 'accepted' for e in self.bridge.snapshot()['history']))
        self.board.say('确认执行')
        time.sleep(.1)
        tasks = [e for e in self.bridge.snapshot()['history'] if e['event'] == 'robot.task' and e['state'] == 'accepted']
        self.assertEqual(len(tasks), 1)
        self.assertEqual(tasks[0]['target'], 'demo')
        self.assertEqual(self.http.requests[-1][2].get('tools', []), [])

    def test_robot_expired_confirmation_never_starts_navigation(self):
        """Confirmation expiry does not turn into an automatic navigation retry."""
        self.enable_tools('tools_robot_navigation')
        self.wait(lambda: len(self.tool_results()) == 1)
        self.finish_robot_prompt()
        time.sleep(1.05)
        self.board.say('确认执行')
        self.wait(lambda: any(e['event'] == 'robot.confirmation' and e.get('result', {}).get('error') == 'confirmation_expired' for e in self.bridge.snapshot()['history']))
        self.assertFalse(any(e['event'] == 'robot.task' for e in self.bridge.snapshot()['history']))

    def test_robot_same_batch_does_not_overwrite_pending_target(self):
        """Two motion calls cannot replace the target the user is being asked to confirm."""
        self.enable_tools('tools_robot_batch')
        self.wait(lambda: len(self.tool_results()) == 2)
        results = self.tool_results()
        self.assertEqual(results[0]['result']['data']['kind'], 'plan')
        self.assertEqual(results[1]['result']['error'], 'confirmation_already_pending')
        self.finish_robot_prompt()
        self.board.say('确认执行')
        self.wait(lambda: any(e['event'] == 'robot.task' and e['state'] == 'accepted' for e in self.bridge.snapshot()['history']))
        tasks = [e for e in self.bridge.snapshot()['history'] if e['event'] == 'robot.task' and e['state'] == 'accepted']
        self.assertEqual([e['kind'] for e in tasks], ['plan'])

    def test_robot_model_cannot_supply_confirmation_parameter(self):
        """A model-supplied confirmed flag is invalid, not user confirmation."""
        self.enable_tools('tools_robot_invalid')
        self.wait(lambda: len(self.tool_results()) == 1)
        self.assertEqual(self.tool_results()[0]['result']['error'], 'invalid_arguments')
        self.assertFalse(any(e['event'] in ('robot.task', 'robot.confirmation') for e in self.bridge.snapshot()['history']))

    def test_robot_stop_final_is_handled_while_speaking(self):
        """Mechanical stop bypasses busy dialogue and the new reply can still speak."""
        self.enable_tools('tools_robot_plan')
        self.wait(lambda: len(self.tool_results()) == 1)
        self.finish_robot_prompt()
        self.board.say('确认执行')
        self.wait(lambda: len(self.starts()) == 2)
        self.wait(lambda: self.bridge.latest_agent['playback'] == 'playing')
        self.board.say('停止机器人')
        self.wait(lambda: any(e['event'] == 'agent.input' and e['kind'] == 'robot_stop' for e in self.bridge.snapshot()['history']))
        self.wait(lambda: len(self.starts()) == 3)
        self.assertFalse(self.bridge.latest_agent['requires_idle_confirmation'])
        self.wait(lambda: any(e['event'] == 'robot.task' and e['state'] == 'cancelled' for e in self.bridge.snapshot()['history']))

    def test_robot_wake_invalidates_unconfirmed_motion(self):
        """A new wake cannot carry an old unconsumed confirmation into its session."""
        self.enable_tools('tools_robot_plan')
        self.wait(lambda: len(self.tool_results()) == 1)
        self.finish_robot_prompt()
        self.http.mode = 'normal'
        self.board.say('你好米可')
        self.wait(lambda: len(self.starts()) == 2)
        self.wait(lambda: self.bridge.latest_agent['playback'] == 'playing')
        self.board.player(5)
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'greeting_completed')
        turn = self.bridge.latest_agent['turn_id']
        self.board.say('确认执行')
        self.wait(lambda: self.bridge.latest_model and self.bridge.latest_model['done'] and self.bridge.latest_model['turn_id'] > turn)
        self.assertFalse(any(e['event'] == 'robot.task' for e in self.bridge.snapshot()['history']))

    def test_robot_pending_motion_can_be_cancelled_without_dispatch(self):
        """User cancellation consumes the pending request without SDK execution."""
        self.enable_tools('tools_robot_navigation')
        self.wait(lambda: len(self.tool_results()) == 1)
        self.finish_robot_prompt()
        self.board.say('取消')
        self.wait(lambda: any(e['event'] == 'robot.confirmation' and e.get('result', {}).get('state') == 'confirmation_cancelled' for e in self.bridge.snapshot()['history']))
        self.assertFalse(any(e['event'] == 'robot.task' for e in self.bridge.snapshot()['history']))

    def test_provider_errors_do_not_leak_key_or_play_queued_tail(self):
        """Report an HTTP failure without logging response bodies or authentication."""
        self.http.mode = 'http_error'
        self.ask()
        self.wait(lambda: self.bridge.latest_agent['phase'] == 'error')
        self.assertEqual(self.bridge.latest_agent['reason'], 'model_http_401')
        self.assertFalse(self.starts())
        self.assertNotIn('private-secret', json.dumps(list(self.bridge.events)))

    def test_tls_hostname_is_verified(self):
        """Trusting a CA must not disable verification of the endpoint hostname."""
        self.bridge.close()
        self.config['llm']['base_url'] = f'https://127.0.0.1:{self.http.server_port}/v1'
        path = self.root / 'wrong-host.json'
        path.write_text(json.dumps(self.config))
        self.bridge = panel.Bridge([EXECUTABLE, '--web-stdio', '--config', str(path)], self.root / 'wrong-host.jsonl')
        self.wait(lambda: self.bridge.latest_agent is not None)
        self.bridge.command({'action': 'confirm_idle'})
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'operator_confirmed_idle')
        self.board.say('你好MICO')
        self.wait(lambda: self.bridge.latest_agent['phase'] == 'error')
        self.assertEqual(self.bridge.latest_agent['reason'], 'model_tls_failed')
        self.assertFalse(self.http.requests)

    def test_model_timeout_and_wake_timeout(self):
        """Expire an unanswered wake and cancel a request stalled before response headers."""
        self.greet('Hi MICO')
        self.wait(lambda: self.bridge.latest_agent['reason'] == 'wake_timeout')
        self.assertFalse(self.http.requests)
        self.http.mode = 'stall'
        self.ask()
        self.wait(lambda: self.bridge.latest_agent['phase'] == 'error')
        self.assertEqual(self.bridge.latest_agent['reason'], 'model_timeout')
        self.assertFalse(self.starts())

    def test_truncated_sse_is_an_error(self):
        """An EOF is not successful model completion and must discard the remaining sentence."""
        self.http.mode = 'truncated'
        self.ask()
        self.wait(lambda: self.bridge.latest_agent['phase'] == 'error')
        self.assertIn(self.bridge.latest_agent['reason'], ('model_missing_done', 'model_stream_truncated'))
        self.board.player(5)
        time.sleep(.1)
        self.assertLessEqual(len(self.starts()), 1)


if __name__ == '__main__':
    unittest.main()
