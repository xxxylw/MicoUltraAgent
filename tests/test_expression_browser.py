"""Optional isolated Chrome check of SVG rendering and real display reconnects."""
import argparse
import asyncio
import base64
import functools
import http.server
import json
from pathlib import Path
import socket
import subprocess
import tempfile
import threading
import time
import urllib.parse
import urllib.request
import websockets

ROOT = Path(__file__).resolve().parents[1]


async def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('executable')
    parser.add_argument('--output', type=Path, default=ROOT / 'build/expression-preview')
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    executable = str(Path(args.executable).resolve())
    class QuietHandler(http.server.SimpleHTTPRequestHandler):
        def log_message(self, *_):
            pass
    handler = functools.partial(QuietHandler, directory=str(ROOT / 'display/renderer'))
    server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    host = f'http://127.0.0.1:{server.server_port}/'
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        probe = socket.socket()
        probe.bind(('127.0.0.1', 0))
        port = probe.getsockname()[1]
        probe.close()
        config = work / 'config.json'
        config.write_text(json.dumps({'display': {'enabled': True, 'port': port}}))
        runtime = None
        chrome = subprocess.Popen(['/usr/bin/google-chrome', '--headless=new', '--no-sandbox',
            '--disable-dev-shm-usage', '--disable-gpu', '--no-first-run', '--remote-debugging-port=0',
            f'--user-data-dir={work / "chrome"}', 'about:blank'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            active = work / 'chrome/DevToolsActivePort'
            for _ in range(150):
                if active.exists():
                    break
                if chrome.poll() is not None:
                    raise RuntimeError('Chrome exited before initialization')
                await asyncio.sleep(.05)
            debug_port = active.read_text().splitlines()[0]
            targets = json.load(urllib.request.urlopen(f'http://127.0.0.1:{debug_port}/json'))
            target = next(t for t in targets if t['type'] == 'page')
            async with websockets.connect(target['webSocketDebuggerUrl'], proxy=None, max_size=8*1024*1024) as ws:
                ident = 0
                errors = []
                async def call(method, params=None):
                    nonlocal ident
                    ident += 1
                    await ws.send(json.dumps({'id': ident, 'method': method, 'params': params or {}}))
                    while True:
                        reply = json.loads(await asyncio.wait_for(ws.recv(), 10))
                        if reply.get('method') == 'Runtime.exceptionThrown':
                            errors.append(reply)
                        if reply.get('id') == ident:
                            assert 'error' not in reply, reply
                            return reply.get('result', {})
                async def js(expression):
                    result = await call('Runtime.evaluate', {'expression': expression, 'returnByValue': True, 'awaitPromise': True})
                    assert 'exceptionDetails' not in result, result
                    return result['result'].get('value')
                async def until(expression, timeout=10):
                    start = time.monotonic()
                    while time.monotonic() - start < timeout:
                        result = await js(expression)
                        if result:
                            return result
                        await asyncio.sleep(.1)
                    raise AssertionError(f'Timed out: {expression}')
                async def shot(name):
                    value = await call('Page.captureScreenshot', {'format': 'png'})
                    (args.output / name).write_bytes(base64.b64decode(value['data']))
                await call('Runtime.enable')
                await call('Page.enable')
                await call('Emulation.setDeviceMetricsOverride', {'width': 1024, 'height': 600, 'deviceScaleFactor': 1, 'mobile': False})
                await call('Page.navigate', {'url': host})
                await until('window.micoDisplay && window.micoDisplay.getMetrics().frames > 2')
                for state in ['idle', 'listening', 'thinking', 'speaking', 'working', 'error']:
                    await js(f"document.querySelector('[data-state={state}]').click()")
                    await asyncio.sleep(.4)
                    assert await js(f'window.micoDisplay.getMetrics().state === {json.dumps(state)}')
                    assert await js("['left','right','mouth'].every(id=>document.getElementById(id).getAttribute('d').length>100)")
                    if state == 'thinking':
                        current = await js('window.micoDisplay.getMetrics().expression')
                        assert current in ['skeptical-left', 'skeptical-right']
                    if state == 'working':
                        current = await js('window.micoDisplay.getMetrics()')
                        assert current['stepCount'] == 5
                        assert current['expression'] in ['attentive-left','glance-down','focused-left','skeptical-left','skeptical-right']
                        assert 3000 <= current['expressionIntervalMs'] <= 10000
                    await shot(f'{state}.png')
                await js("document.querySelector('[data-state=idle]').click();document.dispatchEvent(new KeyboardEvent('keydown',{key:'ArrowRight'}));document.dispatchEvent(new KeyboardEvent('keydown',{key:'ArrowRight'}));document.dispatchEvent(new KeyboardEvent('keydown',{key:'ArrowRight'}));")
                await asyncio.sleep(.4)
                await shot('gaze-right.png')
                with (work / 'runtime.log').open('w') as log:
                    runtime = subprocess.Popen([executable, '--offline', '--config', str(config)], stderr=log)
                    endpoint = f'ws://127.0.0.1:{port}/presentation'
                    await call('Page.navigate', {'url': host + '?endpoint=' + urllib.parse.quote(endpoint, safe='')})
                    await until("window.micoDisplay && window.micoDisplay.getMetrics().state === 'idle' && window.micoDisplay.getSnapshot()")
                    epoch = await js('window.micoDisplay.getSnapshot().runtime_epoch')
                    assert await js('document.getElementById("preview").hidden')
                    await shot('connected.png')
                    runtime.terminate()
                    assert runtime.wait(timeout=3) == 0
                    runtime = None
                    await until("window.micoDisplay.getMetrics().state === 'error'", timeout=8)
                    await shot('expired.png')
                    runtime = subprocess.Popen([executable, '--offline', '--config', str(config)], stderr=log)
                    await until(f"window.micoDisplay.getSnapshot()?.runtime_epoch !== {json.dumps(epoch)} && window.micoDisplay.getMetrics().state === 'idle'", timeout=15)
                    await js("window.dispatchEvent(new Event('mico-pause'))")
                    count = await js('window.micoDisplay.getMetrics().frames')
                    await asyncio.sleep(.2)
                    assert await js('window.micoDisplay.getMetrics().frames') == count
                    await js("window.dispatchEvent(new Event('mico-resume'))")
                    await until("window.micoDisplay.getMetrics().state === 'idle' && window.micoDisplay.getMetrics().connected")
                    metrics = await js('window.micoDisplay.getMetrics()')
                    print(json.dumps({'browser_check': 'passed', 'metrics': metrics, 'screenshots': str(args.output)}))
                assert not errors, errors
        finally:
            if runtime and runtime.poll() is None:
                runtime.terminate()
                runtime.wait(timeout=3)
            chrome.terminate()
            chrome.wait(timeout=5)
            server.shutdown()


if __name__ == '__main__':
    asyncio.run(main())
