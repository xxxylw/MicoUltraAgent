"""Optional live Chrome/CDP check. ASR and TTS interactions are synthetic; no speech is sent.

Requires websockets and an isolated Chrome instance with a local debugging port.
"""
import argparse
import asyncio,base64,json,urllib.request
from pathlib import Path
import websockets

async def main():
 parser=argparse.ArgumentParser(description=__doc__)
 parser.add_argument('--debug-port',type=int,default=9227)
 parser.add_argument('--url',default='http://127.0.0.1:8765/')
 parser.add_argument('--output-dir',type=Path,default=Path('/tmp/micoultra-web-checks'))
 args=parser.parse_args()
 args.output_dir.mkdir(parents=True,exist_ok=True)
 tabs=json.load(urllib.request.urlopen(f'http://127.0.0.1:{args.debug_port}/json/list'))
 url=next(t['webSocketDebuggerUrl'] for t in tabs if t['type']=='page')
 async with websockets.connect(url,max_size=16*1024*1024) as ws:
  counter=0;errors=[]
  async def call(method,params=None):
   nonlocal counter
   counter+=1; ident=counter
   await ws.send(json.dumps({'id':ident,'method':method,'params':params or {}}))
   while True:
    value=json.loads(await ws.recv())
    if value.get('method')=='Runtime.exceptionThrown':errors.append(value)
    if value.get('id')==ident:
     if 'error' in value:raise RuntimeError(value['error'])
     return value.get('result',{})
  async def js(expression):
   result=await call('Runtime.evaluate',{'expression':expression,'returnByValue':True,'awaitPromise':True})
   if 'exceptionDetails' in result:raise RuntimeError(result['exceptionDetails'])
   return result['result'].get('value')
  await call('Runtime.enable');await call('Page.enable')
  await call('Emulation.setDeviceMetricsOverride',{'width':1440,'height':1200,'deviceScaleFactor':1,'mobile':False})
  await call('Page.navigate',{'url':args.url})
  await asyncio.sleep(2)
  real=await js("({control:document.getElementById('control-state').textContent,video:document.getElementById('video-state').textContent,width:document.getElementById('camera').width,height:document.getElementById('camera').height,live:document.getElementById('frame-state').textContent,ready:!document.getElementById('speak').disabled})")
  assert real['ready'] and real['width']==1432 and real['height']==1228 and real['live'].startswith('LIVE'),real
  screenshot=await call('Page.captureScreenshot',{'format':'png','captureBeyondViewport':True})
  (args.output_dir / 'desktop.png').write_bytes(base64.b64decode(screenshot['data']))
  await js("events.close();document.getElementById('clear').click();handle({event:'asr.partial',text:'测试中的增量识别'});handle({event:'asr.final',epoch:99,session_id:'synthetic',stream_id:'test',text:'浏览器测试：<script>不得执行</script>',final_reason:'text_idle_timeout',elapsed_ms:500});handle({event:'asr.final',epoch:99,session_id:'synthetic',stream_id:'test',text:'重复结果',final_reason:'text_idle_timeout',elapsed_ms:510});")
  results=await js("({count:document.querySelectorAll('.message').length,text:document.querySelector('.bubble').textContent,script:document.querySelector('#messages script')!==null,partial:document.getElementById('partial').textContent})")
  assert results['count']==1 and '<script>' in results['text'] and not results['script'] and results['partial']=='—',results
  overlay=await js("handle({event:'faces.frame',epoch:state.imageEpoch,server_ms:state.imageServerMs,image_width:canvas.width,image_height:canvas.height,faces:[{track_id:777,box:[100,100,200,200],offset_px:[0,0]}]});draw();({pixel:Array.from(ctx.getImageData(100,150,1,1).data),count:document.getElementById('face-count').textContent})")
  assert overlay['pixel'][:3]==[120,242,186] and '1' in overlay['count'],overlay
  stale=await js("state.facesAt=performance.now()-600;draw();document.getElementById('face-count').textContent")
  assert '过期' in stale,stale
  await js("window.nativeFetch=window.fetch;window.commands=[];window.fetch=async (url,options)=>{if(options?.method==='POST'){window.commands.push(JSON.parse(options.body));return new Response('{\"accepted\":true}',{status:202,headers:{'Content-Type':'application/json'}});}return window.nativeFetch(url,options);};document.getElementById('tts-text').value='浏览器模拟命令，不向真实板子发送';document.getElementById('speak-form').requestSubmit();")
  await asyncio.sleep(.1)
  await js("document.getElementById('stop').click()")
  commands=await js('window.commands.map(c=>c.action)');assert commands==['speak','stop'],commands
  await js("handle({event:'web.disconnected'})")
  disconnected=await js("document.getElementById('speak').disabled&&document.getElementById('stop').disabled&&document.getElementById('camera-empty').hidden===false")
  assert disconnected
  await call('Page.reload');await asyncio.sleep(1.5)
  await call('Emulation.setDeviceMetricsOverride',{'width':390,'height':844,'deviceScaleFactor':1,'mobile':True})
  await asyncio.sleep(.3)
  mobile=await js('({width:innerWidth,scroll:document.documentElement.scrollWidth})');assert mobile['scroll']<=mobile['width'],mobile
  shot=await call('Page.captureScreenshot',{'format':'png','captureBeyondViewport':True});(args.output_dir / 'mobile.png').write_bytes(base64.b64decode(shot['data']))
  assert not errors,errors
  print(json.dumps({'real_board':real,'synthetic_browser_checks':results,'synthetic_face_overlay':overlay,'stale_overlay_cleared':True,'mocked_commands':commands,'disconnect_clears_ui':disconnected,'mobile':mobile,'javascript_exceptions':len(errors)},ensure_ascii=False))
asyncio.run(main())
