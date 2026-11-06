"""Optional read-only ADB/CDP check of the installed debug APK; no voice or motion."""
import argparse
import asyncio
import base64
import json
from pathlib import Path
import re
import subprocess
import urllib.request
import websockets


async def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--adb', default='adb')
    parser.add_argument('--serial', required=True)
    parser.add_argument('--sequences', action='store_true')
    parser.add_argument('--leave-state', choices=['idle','listening','thinking','speaking','working','error'], default='idle')
    parser.add_argument('--output', type=Path, default=Path('build/expression-rk'))
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    prefix = [args.adb, '-s', args.serial]
    def adb(*parts):
        return subprocess.check_output(prefix + list(parts), text=True, timeout=10).strip()
    pid = adb('shell', 'pidof', 'com.flexiv.mico.expression')
    if not re.fullmatch(r'\d+', pid):
        raise RuntimeError('Expression activity is not running')
    port = adb('forward', 'tcp:0', f'localabstract:webview_devtools_remote_{pid}')
    if not port.isdigit():
        raise RuntimeError('ADB forwarding failed')
    try:
        targets = json.load(urllib.request.urlopen(f'http://127.0.0.1:{port}/json', timeout=5))
        target = next(t for t in targets if t['type'] == 'page')
        async with websockets.connect(target['webSocketDebuggerUrl'], proxy=None, max_size=8*1024*1024, ping_interval=None) as ws:
            ident = 0
            async def call(method, params=None):
                nonlocal ident
                ident += 1
                await ws.send(json.dumps({'id': ident, 'method': method, 'params': params or {}}))
                while True:
                    value = json.loads(await asyncio.wait_for(ws.recv(), 10))
                    if value.get('id') == ident:
                        assert 'error' not in value, value
                        return value.get('result', {})
            async def js(expression):
                value = await call('Runtime.evaluate', {'expression': expression, 'returnByValue': True})
                assert 'exceptionDetails' not in value, 'WebView expression evaluation failed'
                return value['result'].get('value')
            async def shot(name):
                value = await call('Page.captureScreenshot', {'format': 'png'})
                (args.output / name).write_bytes(base64.b64decode(value['data']))
            for _ in range(100):
                if await js('Boolean(window.micoDisplay)'):
                    break
                await asyncio.sleep(.05)
            else:
                raise RuntimeError('Renderer did not initialize')
            definition = json.loads((Path(__file__).resolve().parents[1] / 'display/renderer/face.json').read_text())
            preview = await js('!document.getElementById("preview").hidden')
            if preview:
                for state in ['idle', 'listening', 'thinking', 'speaking', 'working', 'error']:
                    await js(f"document.querySelector('[data-state={state}]').click()")
                    await asyncio.sleep(.4)
                    assert await js(f'window.micoDisplay.getMetrics().state === {json.dumps(state)}')
                    current = await js('window.micoDisplay.getMetrics()')
                    if state == 'thinking':
                        assert current['expression'] in definition['animations']['thinking']['startExpressions']
                    if state in ['idle','working']:
                        assert current['expression'] in {s['expression'] for s in definition['animations'][state]['steps']}
                    await shot(f'{state}.png')
                await js("document.querySelector('[data-state=idle]').click()")
                await asyncio.sleep(.4)
            if preview and args.sequences:
                definition = json.loads((Path(__file__).resolve().parents[1] / 'display/renderer/face.json').read_text())
                for state in ['listening', 'thinking', 'idle', 'working']:
                    await js(f"document.querySelector('[data-state={state}]').click()")
                    animation = definition['animations'][state]
                    steps = animation['steps']
                    selected = []
                    offset = 0
                    for index in range(len(steps)):
                        for _ in range(260):
                            current = await js('window.micoDisplay.getMetrics()')
                            if current['state'] == state and current['stepIndex'] == index:
                                break
                            await asyncio.sleep(.05)
                        else:
                            raise AssertionError(f'{state} did not reach step {index}')
                        expected = current['expression']
                        if index == 0:
                            offset = next(i for i,step in enumerate(steps) if step['expression'] == expected)
                            if state == 'thinking': assert expected in animation['startExpressions']
                        if animation.get('selectionMode') == 'shuffle':
                            assert expected not in selected
                        else:
                            assert expected == steps[(offset+index)%len(steps)]['expression']
                        selected.append(expected)
                        await asyncio.sleep(.55)
                        assert await js(f'window.micoDisplay.getMetrics().expression === {json.dumps(expected)}')
                        await shot(f'{state}-{expected}.png')
                await js("document.querySelector('[data-state=idle]').click()")
            if preview:
                await js(f"document.querySelector('[data-state={args.leave_state}]').click()")
                await asyncio.sleep(.6)
            before = await js('window.micoDisplay.getMetrics()')
            await asyncio.sleep(5)
            after = await js('window.micoDisplay.getMetrics()')
            assert after['frames'] > before['frames'], 'Renderer is not advancing'
            if after['state'] in ['idle','listening','thinking','working']:
                assert 3000 <= after['expressionIntervalMs'] <= 10000, 'Unexpected expression interval'
            assert await js("['left','right','mouth'].every(id => document.getElementById(id).getAttribute('d').length > 100)")
            await shot('current.png')
            result = {'preview': preview, 'before': before, 'after': after,
                      'sample_seconds': 5, 'submitted_frames': after['frames']-before['frames']}
            (args.output / 'metrics.json').write_text(json.dumps(result, indent=2))
            print(json.dumps(result))
    finally:
        adb('forward', '--remove', 'tcp:' + port)


if __name__ == '__main__':
    asyncio.run(main())
