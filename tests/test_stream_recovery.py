"""Live browser regression: a stalled image request must not permanently freeze the panel.

Requires websockets and isolated Chrome on port 9227. No speaker commands are sent.
"""
import asyncio
import json
import urllib.request
import websockets


async def main():
    version = json.load(urllib.request.urlopen('http://127.0.0.1:9227/json/version'))
    async with websockets.connect(version['webSocketDebuggerUrl'], proxy=None) as browser:
        await browser.send(json.dumps({'id': 1, 'method': 'Target.createTarget', 'params': {'url': 'about:blank'}}))
        while True:
            result = json.loads(await browser.recv())
            if result.get('id') == 1:
                target = result['result']['targetId']
                break
    try:
        async with websockets.connect(f'ws://127.0.0.1:9227/devtools/page/{target}', proxy=None) as socket:
            pending = {}
            ident = 0
            held = None
            async def call(method, params=None):
                nonlocal ident
                ident += 1
                current = ident
                future = asyncio.get_running_loop().create_future()
                pending[current] = future
                await socket.send(json.dumps({'id': current, 'method': method, 'params': params or {}}))
                return await asyncio.wait_for(future, 10)
            async def receive():
                nonlocal held
                async for raw in socket:
                    event = json.loads(raw)
                    if 'id' in event:
                        future = pending.pop(event['id'], None)
                        if future and not future.done():
                            future.set_result(event.get('result', {}))
                    elif event.get('method') == 'Fetch.requestPaused':
                        request = event['params']['requestId']
                        if held is None:
                            held = request
                        else:
                            asyncio.create_task(call('Fetch.continueRequest', {'requestId': request}))
            task = asyncio.create_task(receive())
            async def evaluate(expression):
                result = await call('Runtime.evaluate', {'expression': expression, 'returnByValue': True})
                return result['result'].get('value')
            await call('Page.enable')
            await call('Page.addScriptToEvaluateOnNewDocument', {'source': '''
                window.imageUrls=new Set();window.peakImageUrls=0;
                const create=URL.createObjectURL.bind(URL),revoke=URL.revokeObjectURL.bind(URL);
                URL.createObjectURL=value=>{const url=create(value);imageUrls.add(url);peakImageUrls=Math.max(peakImageUrls,imageUrls.size);return url;};
                URL.revokeObjectURL=url=>{imageUrls.delete(url);revoke(url);};
            '''})
            await call('Page.navigate', {'url': 'http://127.0.0.1:8765/'})
            for _ in range(30):
                await asyncio.sleep(.1)
                if await evaluate("typeof state!=='undefined'&&state.imageSeq>0"):
                    break
            before = await evaluate('state.imageSeq')
            assert before > 0, 'Live image was not ready'
            await call('Fetch.enable', {'patterns': [{'urlPattern': '*/frame.jpg*', 'requestStage': 'Request'}]})
            await asyncio.sleep(4)
            after = await evaluate("({sequence:state.imageSeq,label:document.getElementById('frame-state').textContent,web:state.web})")
            print(json.dumps({'before': before, 'after': after, 'held_one_image_request': held is not None}), flush=True)
            assert held is not None and after['sequence'] > before, 'Image loop never recovered after a stalled request'
            await call('Fetch.disable')
            first=after['sequence']
            for _ in range(15):
                await asyncio.sleep(1)
                stable=await evaluate("({seq:state.imageSeq,urls:imageUrls.size,peak:peakImageUrls,messages:document.querySelectorAll('.message').length,timeline:document.getElementById('timeline').children.length})")
                assert stable['urls']<=2 and stable['peak']<=2 and stable['messages']<=100 and stable['timeline']<=80,stable
            assert stable['seq']>first+15,stable
            print(json.dumps({'stable_seconds':15,'after':stable,'image_progress':stable['seq']-first}),flush=True)
            task.cancel()
            try:
                await task
            except asyncio.CancelledError:
                pass
    finally:
        async with websockets.connect(version['webSocketDebuggerUrl'], proxy=None) as browser:
            await browser.send(json.dumps({'id': 2, 'method': 'Target.closeTarget', 'params': {'targetId': target}}))
            await browser.recv()


if __name__ == '__main__':
    asyncio.run(main())
