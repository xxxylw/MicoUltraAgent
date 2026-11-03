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
 parser.add_argument('--skip-screenshots',action='store_true')
 parser.add_argument('--output-dir',type=Path,default=Path('/tmp/micoultra-web-checks'))
 args=parser.parse_args()
 args.output_dir.mkdir(parents=True,exist_ok=True)
 browser_url=json.load(urllib.request.urlopen(f'http://127.0.0.1:{args.debug_port}/json/version'))['webSocketDebuggerUrl']
 async with websockets.connect(browser_url,proxy=None) as browser:
  await browser.send(json.dumps({'id':1,'method':'Target.createTarget','params':{'url':'about:blank'}}))
  while True:
   reply=json.loads(await browser.recv())
   if reply.get('id')==1:
    target=reply['result']['targetId'];break
 url=f'ws://127.0.0.1:{args.debug_port}/devtools/page/{target}'
 async with websockets.connect(url,max_size=16*1024*1024,proxy=None) as ws:
  counter=0;errors=[]
  async def call(method,params=None):
   nonlocal counter
   counter+=1; ident=counter
   await ws.send(json.dumps({'id':ident,'method':method,'params':params or {}}))
   while True:
    value=json.loads(await asyncio.wait_for(ws.recv(),10))
    if value.get('method')=='Runtime.exceptionThrown':errors.append(value)
    if value.get('id')==ident:
     if 'error' in value:raise RuntimeError(value['error'])
     return value.get('result',{})
  async def js(expression):
   result=await call('Runtime.evaluate',{'expression':expression,'returnByValue':True,'awaitPromise':True})
   if 'exceptionDetails' in result:raise RuntimeError(result['exceptionDetails'])
   return result['result'].get('value')
  async def save_screenshot(name):
   if args.skip_screenshots:return
   shot=await call('Page.captureScreenshot',{'format':'png','captureBeyondViewport':True})
   (args.output_dir / name).write_bytes(base64.b64decode(shot['data']))
  await call('Runtime.enable');await call('Page.enable')
  await call('Emulation.setDeviceMetricsOverride',{'width':1440,'height':1200,'deviceScaleFactor':1,'mobile':False})
  await call('Page.navigate',{'url':args.url})
  await asyncio.sleep(2)
  for attempt in range(20):
   real=await js("({control:document.getElementById('control-state').textContent,video:document.getElementById('video-state').textContent,width:document.getElementById('camera').naturalWidth,height:document.getElementById('camera').naturalHeight,live:document.getElementById('frame-state').textContent,ready:!document.getElementById('speak').disabled})")
   if real['ready'] and real['width']==1432 and real['height']==1228 and real['live'].startswith('LIVE'):break
   await asyncio.sleep(.25)
  assert real['ready'] and real['width']==1432 and real['height']==1228 and real['live'].startswith('LIVE'),real
  await save_screenshot('desktop.png')
  await js("events.close();document.getElementById('clear').click();handle({event:'asr.partial',text:'测试中的增量识别'});handle({event:'asr.final',epoch:99,session_id:'synthetic',stream_id:'test',text:'浏览器测试：<script>不得执行</script>',final_reason:'text_idle_timeout',elapsed_ms:500});handle({event:'asr.final',epoch:99,session_id:'synthetic',stream_id:'test',text:'重复结果',final_reason:'text_idle_timeout',elapsed_ms:510});")
  results=await js("({count:document.querySelectorAll('.message').length,text:document.querySelector('.bubble').textContent,script:document.querySelector('#messages script')!==null,partial:document.getElementById('partial').textContent})")
  assert results['count']==1 and '<script>' in results['text'] and not results['script'] and results['partial']=='—',results
  accepted=await js("handle({event:'agent.input',epoch:99,session_id:'synthetic',stream_id:'test',text:'浏览器测试：<script>不得执行</script>',kind:'question'});({count:document.querySelectorAll('.message').length,badge:document.querySelector('.message .badge').textContent})")
  assert accepted['count']==1 and accepted['badge']=='已提交问题',accepted

  overlay=await js("handle({event:'faces.frame',epoch:state.imageEpoch,server_ms:state.imageServerMs,image_width:camera.naturalWidth,image_height:camera.naturalHeight,faces:[{track_id:777,box:[100,100,200,200],offset_px:[0,0]}]});draw();({x:document.querySelector('#face-overlay rect').getAttribute('x'),width:document.querySelector('#face-overlay rect').getAttribute('width'),count:document.getElementById('face-count').textContent})")
  assert overlay['x']=='100' and overlay['width']=='200' and '1' in overlay['count'],overlay
  speaker=await js("""(()=>{
    const faces=[{track_id:777,box:[100,100,200,200],offset_px:[0,0]},{track_id:888,box:[400,100,200,200],offset_px:[0,0]}];
    const refresh=()=>{state.facesAt=performance.now();state.imageAt=performance.now();state.faces.server_ms=state.imageServerMs;draw();};
    handle({event:'faces.frame',epoch:state.imageEpoch,server_ms:state.imageServerMs,image_width:1432,image_height:1228,faces});
    const vad=id=>handle({event:'vad.event',epoch:state.controlEpoch,face_id:id,status:'1'});
    const selected=()=>Array.from(overlay.querySelectorAll('rect')).map(r=>r.getAttribute('stroke'));
    vad('777');refresh();const first=selected();
    vad('888');refresh();const second=selected();
    vad('999');refresh();const unknown=$('speaker-match').textContent, unmatched=selected();
    vad('888');state.vadAt-=2100;refresh();const expired=$('speaker-match').textContent, cleared=selected();
    vad('888');handle({event:'board.connection',channel:'control',epoch:state.controlEpoch,ready:false});refresh();const disconnected=$('speaker-match').textContent;
    handle({event:'board.connection',channel:'control',epoch:99,ready:true});
    vad('888');state.vad.epoch=98;refresh();const oldEpoch=$('speaker-match').textContent;
    state.vad=null;
    return {first,second,unknown,unmatched,expired,cleared,disconnected,oldEpoch};
  })()""")
  assert speaker['first']==['#ffce57','#78f2ba'] and speaker['second']==['#78f2ba','#ffce57'],speaker
  assert all(c=='#78f2ba' for c in speaker['unmatched']+speaker['cleared']),speaker
  assert '未匹配' in speaker['unknown'] and '过期' in speaker['expired'] and '中断' in speaker['disconnected'] and '过期' in speaker['oldEpoch'],speaker
  stale=await js("state.facesAt=performance.now()-600;draw();document.getElementById('face-count').textContent")
  assert '过期' in stale,stale
  await js("window.nativeFetch=window.fetch;window.commands=[];window.fetch=async (url,options)=>{if(options?.method==='POST'){window.commands.push(JSON.parse(options.body));return new Response('{\"accepted\":true}',{status:202,headers:{'Content-Type':'application/json'}});}return window.nativeFetch(url,options);};document.getElementById('tts-text').value='浏览器模拟命令，不向真实板子发送';document.getElementById('tts-text').dispatchEvent(new KeyboardEvent('keydown',{key:'Enter',bubbles:true,cancelable:true}));")
  await asyncio.sleep(.1)
  assert await js("document.getElementById('tts-text').value===''")
  await js("document.getElementById('stop').click()")
  commands=await js('window.commands.map(c=>c.action)');assert commands==['speak','stop'],commands
  vision=await js("""(()=>{
    handle({event:'vision.snapshot',turn_id:880,image:{attached:true,width:2,height:2,age_ms_at_question:50}});
    return {toggleAbsent:$('vision-enabled')===null,text:$('vision-status').textContent};
  })()""")
  assert vision['toggleAbsent'] and '2×2' in vision['text'],vision
  await js("handle({event:'agent.state',turn_id:890,phase:'thinking',name:'MICO',enabled:true,model_generating:true});handle({event:'model.delta',turn_id:890,text:'第一句。'});")
  await asyncio.sleep(.2)
  streaming=await js("({text:state.messageNodes.get('model/890').querySelector('.bubble').textContent,generating:state.agent.model_generating})")
  assert streaming=={'text':'第一句。','generating':True},streaming
  await js("handle({event:'model.delta',turn_id:890,text:'第二句。'});")
  incremental=await js("state.messageNodes.get('model/890').querySelector('.bubble').textContent")
  assert incremental=='第一句。第二句。',incremental
  model=await js("""(()=>{
    handle({event:'agent.state',turn_id:901,phase:'thinking',name:'MICO',enabled:true,requires_idle_confirmation:false});
    handle({event:'model.delta',turn_id:901,text:'第一段'});
    handle({event:'model.delta',turn_id:900,text:'旧轮次不显示'});
    handle({event:'model.delta',turn_id:901,text:'<img src=x onerror=alert(1)>'});
    const node=state.messageNodes.get('model/901');const partial=node.querySelector('.bubble').textContent,escaped=node.querySelector('img')===null,count=document.querySelectorAll('.message.assistant[data-turn="901"]').length;
    handle({event:'agent.state',turn_id:902,phase:'listening',name:'MICO',enabled:true,requires_idle_confirmation:true});
    handle({event:'model.done',turn_id:901,text:'取消后不得恢复'});
    return {partial,escaped,count,cancelled:node.querySelector('.bubble').textContent,badge:node.querySelector('.badge').textContent,notice:!$('playback-notice').hidden};
  })()""")
  assert model['partial']=='第一段<img src=x onerror=alert(1)>' and model['escaped'],model
  assert model['cancelled']==model['partial'] and model['badge']=='已停止' and model['notice'] and model['count']==1,model
  layout=await js("""(()=>{
    const user=document.querySelector('.message.user:not(.manual)'),assistant=document.querySelector('.message.assistant');
    return {userSide:getComputedStyle(user).alignSelf,assistantSide:getComputedStyle(assistant).alignSelf,userRight:user.getBoundingClientRect().right,assistantRight:assistant.getBoundingClientRect().right,userAvatar:user.dataset.avatar,assistantAvatar:assistant.dataset.avatar};
  })()""")
  assert layout['userSide']=='flex-end' and layout['assistantSide']=='flex-start' and layout['userRight']>layout['assistantRight'],layout
  assert layout['userAvatar']=='我' and layout['assistantAvatar']=='M',layout
  await save_screenshot('synthetic-chat-layout.png')

  restarted=await js("""(()=>{
    handle({event:'agent.state',turn_id:3,phase:'thinking',name:'MICO',enabled:true});
    handle({event:'model.done',turn_id:3,text:'旧进程回复'});
    handle({event:'asr.final',epoch:1,session_id:'old-run',stream_id:'old-run',text:'旧进程问题'});
    handle({event:'web.snapshot',alive:true,connections:{},history:[],agent:{event:'agent.state',turn_id:1,phase:'idle',name:'MICO',enabled:true},model:null});
    handle({event:'agent.input',kind:'wake',epoch:1,session_id:'new-run',stream_id:'new-run',text:'新进程唤醒',turn_id:2});
    handle({event:'agent.state',turn_id:3,phase:'thinking',name:'MICO',enabled:true});
    handle({event:'model.delta',turn_id:3,text:'新进程回复'});
    return Array.from(document.querySelectorAll('#messages .bubble')).map(n=>n.textContent);
  })()""")
  assert restarted==['新进程唤醒','新进程回复'],restarted
  resynced=await js("""(()=>{
    handle({event:'web.snapshot',alive:true,connections:{},history:[{event:'agent.input',kind:'question',epoch:1,session_id:'resume',stream_id:'resume',text:'当前问题',turn_id:4}],agent:{event:'agent.state',turn_id:4,phase:'thinking',name:'MICO',enabled:true},model:{turn_id:4,text:'已接收的半句',done:false}});
    handle({event:'model.delta',turn_id:4,text:'继续生成。'});
    return Array.from(document.querySelectorAll('#messages .bubble')).map(n=>n.textContent);
  })()""")
  assert resynced==['当前问题','已接收的半句继续生成。'],resynced
  restored=await js("""(()=>{
    handle({event:'web.snapshot',alive:true,connections:{control:{event:'board.connection',channel:'control',epoch:99,ready:true}},history:[{event:'model.done',turn_id:903,text:'刷新恢复测试'}],agent:{event:'agent.state',turn_id:903,name:'MICO',phase:'idle',reason:'answer_completed',enabled:true,playback:'idle',requires_idle_confirmation:false},model:{turn_id:903,text:'刷新恢复测试',done:true},server_now_ms:1});
    const node=state.messageNodes.get('model/903');
    return {count:document.querySelectorAll('.assistant[data-turn="903"]').length,text:node.querySelector('.bubble').textContent,badge:node.querySelector('.badge').textContent,notice:$('playback-notice').hidden};
  })()""")
  assert restored=={'count':1,'text':'刷新恢复测试','badge':'播报完成','notice':True},restored
  ended=await js("""(()=>{
    handle({event:'agent.state',turn_id:904,name:'MICO',phase:'thinking',reason:'model_requested',enabled:true,playback:'idle',requires_idle_confirmation:false});
    handle({event:'model.done',turn_id:904,text:'再见，需要时叫我。'});
    handle({event:'agent.state',turn_id:904,name:'MICO',phase:'idle',reason:'conversation_ended',enabled:true,playback:'idle',requires_idle_confirmation:false});
    const node=state.messageNodes.get('model/904');
    return {text:node.querySelector('.bubble').textContent,badge:node.querySelector('.badge').textContent,hint:$('dialogue-help').textContent};
  })()""")
  assert ended['text']=='再见，需要时叫我。' and ended['badge']=='播报完成' and '对话已结束' in ended['hint'],ended
  robot=await js("""(()=>{
    handle({event:'robot.task',task_id:'synthetic-robot',target:'demo',state:'unknown',mode:'simulated',reason:'interlock_lost'});
    return $('timeline').firstChild.textContent;
  })()""")
  assert '结果未知' in robot and 'demo' in robot and 'interlock_lost' in robot,robot
  await js("handle({event:'web.disconnected'})")
  disconnected=await js("document.getElementById('speak').disabled&&document.getElementById('stop').disabled&&document.getElementById('camera-empty').hidden===false")
  assert disconnected
  await call('Page.reload');await asyncio.sleep(1.5)
  await call('Emulation.setDeviceMetricsOverride',{'width':390,'height':844,'deviceScaleFactor':1,'mobile':True})
  await asyncio.sleep(.3)
  mobile=await js('({width:innerWidth,scroll:document.documentElement.scrollWidth})');assert mobile['scroll']<=mobile['width'],mobile
  await save_screenshot('mobile.png')
  assert not errors,errors
  print(json.dumps({'real_board':real,'camera_status_ui':vision,'synthetic_browser_checks':results,'synthetic_face_overlay':overlay,'speaker_matching':speaker,'streaming_model_ui':model,'chat_bubble_layout':layout,'restart_bubbles':restarted,'resync_stream':resynced,'restored_dialogue':restored,'stale_overlay_cleared':True,'mocked_commands':commands,'disconnect_clears_ui':disconnected,'mobile':mobile,'javascript_exceptions':len(errors)},ensure_ascii=False))
 async with websockets.connect(browser_url,proxy=None) as browser:
  await browser.send(json.dumps({'id':2,'method':'Target.closeTarget','params':{'targetId':target}}))
  await browser.recv()
asyncio.run(main())
