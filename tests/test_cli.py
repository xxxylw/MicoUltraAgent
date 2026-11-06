"""Black-box CLI/config/lifecycle contract; no board or network needed."""
import json
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import unittest

EXECUTABLE = str(Path(sys.argv.pop(1)).resolve())


class CliTests(unittest.TestCase):
    def invoke(self, *args):
        """Run the CLI and capture output with a timeout."""
        return subprocess.run([EXECUTABLE, *args], capture_output=True, text=True, timeout=3)

    def test_help_without_hardware(self):
        """Check help without hardware."""
        result = self.invoke('--help')
        self.assertEqual(result.returncode, 0)
        self.assertIn('--check-config', result.stdout)

    def test_file_and_cli_precedence(self):
        """Check file merging and CLI override order."""
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'config.json'
            path.write_text(json.dumps({'board': {'host': '127.0.0.1', 'port': 2345},
                                        'logging': {'level': 'debug'}}))
            for args in [('--port', '3456', '--config', str(path)),
                         ('--config', str(path), '--port', '3456')]:
                result = self.invoke(*args, '--check-config')
                self.assertEqual(result.returncode, 0, result.stderr)
                data = json.loads(result.stdout)
                self.assertEqual(data['board'], {'host': '127.0.0.1', 'port': 3456})
                self.assertEqual(data['timeouts']['ack_ms'], 300)
                self.assertEqual(data['logging']['level'], 'debug')

    def test_web_stdio_enables_images(self):
        """Enable local JPEG delivery only for the explicit web bridge mode."""
        result = self.invoke('--web-stdio', '--check-config')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertTrue(json.loads(result.stdout)['video']['receive_images'])

    def test_unified_model_config_and_redaction(self):
        """Keep secrets out of effective config and require HTTPS for enabled models."""
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'config.json'
            value = {'agent': {'name': '小米'}, 'asr': {'text_idle_ms': 700},
                     'llm': {'enabled': True, 'base_url': 'https://localhost/v1',
                             'model': 'test', 'api_key': 'private-secret'}}
            path.write_text(json.dumps(value))
            result = self.invoke('--config', str(path), '--check-config')
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertNotIn('private-secret', result.stdout + result.stderr)
            self.assertEqual(json.loads(result.stdout)['asr']['text_idle_ms'], 700)
            value['llm']['base_url'] = 'http://localhost/v1'
            path.write_text(json.dumps(value))
            result = self.invoke('--config', str(path), '--check-config')
            self.assertEqual(result.returncode, 2)
            self.assertNotIn('private-secret', result.stdout + result.stderr)

    def test_optional_thinking_setting(self):
        """Omit provider defaults unless thinking is explicitly configured."""
        self.assertIsNone(json.loads(self.invoke('--check-config').stdout)['llm']['enable_thinking'])
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'thinking.json'
            for setting in [True, False]:
                path.write_text(json.dumps({'llm': {'enable_thinking': setting}}))
                result = self.invoke('--config', str(path), '--check-config')
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(json.loads(result.stdout)['llm']['enable_thinking'], setting)
            for setting in [0, 'false', None]:
                path.write_text(json.dumps({'llm': {'enable_thinking': setting}}))
                self.assertEqual(self.invoke('--config', str(path), '--check-config').returncode, 2)

    def test_camera_defaults_and_web_image_delivery(self):
        """Vision is opt-in and requires actual local image delivery."""
        defaults = json.loads(self.invoke('--check-config').stdout)
        self.assertTrue(defaults['vision']['enabled'])
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'vision.json'
            path.write_text(json.dumps({'vision': {'enabled': True}}))
            result = self.invoke('--config', str(path), '--web-stdio', '--check-config')
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertTrue(json.loads(result.stdout)['video']['receive_images'])
            result = self.invoke('--config', str(path), '--faces', 'off', '--check-config')
            self.assertEqual(result.returncode, 0)
            self.assertFalse(json.loads(result.stdout)['video']['enabled'])

    def test_tts_config(self):
        """Accept voice settings and retain zero and maximum parameter values."""
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'tts.json'
            for speed, volume in [(60, 40), (0, 100), (100, 0)]:
                tts = {'vcn': 'x5_lingxiaotang_flow', 'speed': speed, 'volume': volume}
                path.write_text(json.dumps({'tts': tts}))
                result = self.invoke('--config', str(path), '--check-config')
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(json.loads(result.stdout)['tts'], dict(tts, recovery='manual'))
            for mode in ['manual', 'reset']:
                path.write_text(json.dumps({'tts': {'recovery': mode}}))
                result = self.invoke('--config', str(path), '--check-config')
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(json.loads(result.stdout)['tts']['recovery'], mode)
            for tts in [{'speed': -1}, {'speed': 101}, {'volume': 101}, {'volume': -1},
                        {'speed': 1.5}, {'volume': True}, {'speed': '60'}, {'vcn': 3},
                        {'vcn': 'bad,voice'}, {'vcn': 'x' * 129}, {'recovery': 'assume_idle'}, {'recovery': True}, {'unknown': 1}]:
                path.write_text(json.dumps({'tts': tts}))
                self.assertEqual(self.invoke('--config', str(path), '--check-config').returncode, 2, tts)

    def test_invalid_cli(self):
        """Check invalid options return exit code 2."""
        for args in [('--port', '65536'), ('--port', '-1'), ('--port', '2x'),
                     ('--host', 'garbage'), ('--host', '0.0.0.0'),
                     ('--ack-timeout-ms', '0'), ('--log-level', 'bogus'),
                     ('--images', 'yes'), ('--video-port', '0'),
                     ('--faces', 'off', '--images', 'on'), ('--offline', '--tts', 'test'),
                     ('--tts', 'test', '--stop-tts'), ('--web-stdio', '--faces', 'off'),
                     ('--run-for-ms', '0'), ('--port',), ('--unknown',)]:
            with self.subTest(args=args):
                result = self.invoke(*args, '--check-config')
                self.assertEqual(result.returncode, 2)
                self.assertEqual(json.loads(result.stderr)['event'], 'config.error')

    def test_invalid_files(self):
        """Reject invalid config without exposing secrets."""
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'config.json'
            for data in ['{"vision":{"enabled":1}}', '{"vision":{"max_image_bytes":0}}',
                         '{"vision":{"max_frame_age_ms":0}}', '{"vision":{"unknown":true}}', '{"tools":{"enabled":["missing"]}}', '{"tools":{"enabled":["get_device_status","get_device_status"]}}',
                         '{"tools":{"max_calls_per_turn":0}}', '{"tools":{"max_rounds_per_turn":0}}',
                         '{"tools":{"max_rounds_per_turn":3}}', '{"context":{"time_zone":"../UTC"}}', '{"context":{"time_zone":"Missing/Zone"}}',
                         '{"context":{"history_turns":33}}', '{"context":{"history_bytes":0}}', 'not-json', '[]', '{"board":{"port":70000}}',
                         '{"board":{"port":1.5}}', '{"board":{"port":true}}',
                         '{"robot":{"mode":"missing"}}', '{"robot":{"poll_ms":500,"stale_ms":100}}', '{"robot":{"plans":["demo","demo"]}}', '{"robot":{"stations":[""]}}', '{"robot":{"mode":"native"}}', '{"logging":{"level":3}}', '{"video":{"enabled":1}}', '{"api_key":"private-secret"}']:
                path.write_text(data)
                result = self.invoke('--config', str(path), '--check-config')
                self.assertEqual(result.returncode, 2, data)
                self.assertNotIn('private-secret', result.stderr)
            result = self.invoke('--config', str(path.parent / 'missing'), '--check-config')
            self.assertEqual(result.returncode, 2)

    def test_timed_shutdown_logs(self):
        """Check timed shutdown events and elapsed time."""
        result = self.invoke('--offline', '--run-for-ms', '20')
        self.assertEqual(result.returncode, 0, result.stderr)
        events = [json.loads(line) for line in result.stderr.splitlines()]
        self.assertEqual([item['event'] for item in events],
                         ['runtime.started', 'runtime.stopping', 'runtime.stopped'])
        self.assertFalse(events[0]['board_connected'])
        self.assertEqual(events[1]['reason'], 'duration')
        self.assertGreaterEqual(events[-1]['elapsed_ms'], 20)

    def test_signals(self):
        """Check orderly shutdown for SIGINT and SIGTERM."""
        for signum in (signal.SIGINT, signal.SIGTERM):
            with self.subTest(signal=signum):
                with subprocess.Popen([EXECUTABLE, '--offline'], stdout=subprocess.PIPE,
                                      stderr=subprocess.PIPE, text=True) as process:
                    try:
                        started = json.loads(process.stderr.readline())
                        self.assertEqual(started['event'], 'runtime.started')
                        process.send_signal(signum)
                        _, stderr = process.communicate(timeout=3)
                        self.assertEqual(process.returncode, 0, stderr)
                        events = [json.loads(line) for line in stderr.splitlines()]
                        self.assertEqual(events[0]['signal'], signum)
                        self.assertEqual(events[-1]['event'], 'runtime.stopped')
                    finally:
                        if process.poll() is None:
                            process.kill()
                            process.wait()


if __name__ == '__main__':
    unittest.main()
