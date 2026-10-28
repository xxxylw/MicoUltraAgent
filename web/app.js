'use strict';
const $ = id => document.getElementById(id);
const state = {control:false, web:false, faces:null, facesAt:0, imageUrl:null, imageAt:0,
  modelTurn:null, agent:null, modelText:"", imageEpoch:null, imageServerMs:0, imageSeq:0, vad:null, vadAt:0, controlEpoch:null,
  messageKeys:new Set(), pending:new Map()};
const camera=$('camera'), overlay=$('face-overlay');
let frameController=null, lastEventAt=performance.now(), overlayKey='';
const phaseNames={submitted:'已提交 · 等待反馈',stop_submitted:'停止指令已提交',synthesis_started:'合成开始',synthesis_ended:'合成结束 · 播放待确认'};
function chip(id,text,good){$(id).textContent=text;$(id).className='chip '+(good?'good':'');}
function controls(){ $('speak').disabled=$('stop').disabled=!(state.web&&state.control);$('confirm-idle').disabled=!(state.web&&state.control); }
function setWeb(connected){state.web=connected;$('web-state').textContent=connected?'面板已连接':'面板连接中断';$('web-state').className='status '+(connected?'good':'bad');controls();}
function clearCamera(){
  if(state.imageUrl)URL.revokeObjectURL(state.imageUrl);
  state.imageUrl=null;state.imageSeq=0;state.faces=null;overlayKey='';
  camera.removeAttribute('src');camera.hidden=true;overlay.replaceChildren();
  $('camera-empty').hidden=false;$('frame-state').textContent='暂无新图像';$('face-count').textContent='等待新的人脸数据';
  speakerMatch([]);
}
function timeLabel(event){return typeof event.elapsed_ms==='number'?(event.elapsed_ms/1000).toFixed(3)+'s':new Date().toLocaleTimeString('zh-CN',{hour12:false});}
function message(text,label,badge,key,manual=false,event={}){
  if(state.messageKeys.has(key))return;
  state.messageKeys.add(key);$('conversation-empty').hidden=true;
  const item=document.createElement('div');item.className='message'+(manual?' manual':'');
  const head=document.createElement('div');head.className='message-head';
  const name=document.createElement('b');name.textContent=label;
  const stamp=document.createElement('span');stamp.textContent=timeLabel(event);
  const tag=document.createElement('span');tag.className='badge';tag.textContent=badge;
  head.append(name,stamp,tag);const bubble=document.createElement('div');bubble.className='bubble';bubble.textContent=text||'（空识别结果）';item.append(head,bubble);$('messages').append(item);
  if($('messages').querySelectorAll('.message').length>100){$('messages').querySelector('.message').remove();state.messageKeys.delete(state.messageKeys.values().next().value);}
  $('messages').scrollTop=$('messages').scrollHeight;
}
function timeline(e,text){const li=document.createElement('li');li.textContent=`${timeLabel(e)}  ${text}`;$('timeline').prepend(li);while($('timeline').children.length>80)$('timeline').lastChild.remove();}
function handle(e){
  if(e.event==='web.snapshot'){
    setWeb(Boolean(e.alive));state.control=false;state.vad=null;
    for(const connection of Object.values(e.connections))handle(connection);
    for(const item of e.history)handle(item);
    if(e.partial)handle(e.partial);
    if(e.faces)handle(e.faces);
    if(e.agent)handle(e.agent);
    if(e.model){state.modelTurn=e.model.turn_id;state.modelText=e.model.text;$('model-text').textContent=e.model.text;$('model-state').textContent=e.model.done?'生成完成':'生成中';}
    if(e.vad){state.vad=e.vad;state.vadAt=performance.now()-Math.max(0,e.server_now_ms-e.vad.server_ms);}
    controls();return;
  }
  if(e.event==='web.disconnected'){setWeb(false);state.control=false;chip('control-state','语音 · 连接失效',false);chip('video-state','视觉 · 连接失效',false);$('partial').textContent='—';clearCamera();return;}
  if(e.event==='board.connection'){
    if(e.channel==='control'){
      if(!e.ready||state.controlEpoch!==e.epoch)state.vad=null;
      state.controlEpoch=e.epoch;
    }
    if(e.channel==='control'){state.control=Boolean(e.ready);chip('control-state',e.ready?'语音 · 已连接':'语音 · 未连接',e.ready);if(!e.ready){$('partial').textContent='—';$('asr-state').textContent='连接中断';}}
    if(e.channel==='faces'){chip('video-state',e.ready?'视觉 · 已连接':'视觉 · 未连接',e.ready);clearCamera();}
    controls();return;
  }
  if(e.event==='agent.state'){
    state.agent=e;
    const names={idle:'等待唤醒',listening:'已唤醒 · 等待提问',thinking:'正在思考',speaking:'正在播报',error:'对话异常'};
    $('agent-state').textContent=e.enabled?`${names[e.phase]||e.phase} · ${e.name}`:'对话未启用';
    $('model-state').textContent=e.enabled?(e.requires_idle_confirmation?'播放未知 · 需确认空闲':names[e.phase]||e.phase):'模型未启用';
    if(e.phase==='listening'||e.phase==='error'){state.modelTurn=null;state.modelText='';$('model-text').textContent=e.phase==='error'?e.reason:'等待下一句话';}
    return;
  }
  if(e.event==='model.delta'){
    if(state.agent&&e.turn_id!==state.agent.turn_id)return;
    if(state.modelTurn!==e.turn_id){state.modelTurn=e.turn_id;state.modelText='';}
    state.modelText=(state.modelText+e.text).slice(-32768);$('model-text').textContent=state.modelText;$('model-state').textContent='流式生成中';return;
  }
  if(e.event==='model.done'){
    if(state.agent&&e.turn_id!==state.agent.turn_id)return;
    state.modelText=e.text;$('model-text').textContent=e.text;$('model-state').textContent='生成完成';
    message(e.text,'模型','LLM',`model/${e.turn_id}`,false,e);return;
  }
  if(e.event==='playback.event'){
    const labels={1:'开始',2:'暂停',3:'恢复',4:'进度',5:'完成'};
    if(e.status!==4)timeline(e,`播放器 · ${labels[e.status]||e.status}`);
    return;
  }
  if(e.event==='faces.frame'){state.faces=e;state.facesAt=performance.now();return;}
  if(e.event==='asr.partial'){$('partial').textContent=e.text||'—';$('asr-state').textContent='PARTIAL';return;}
  if(e.event==='asr.final'){
    $('partial').textContent='—';$('asr-state').textContent='本轮已结束';
    message(e.text,'用户',e.final_reason==='text_idle_timeout'?'Final · 文字空闲':'Final · 板端结束',`${e.epoch}/${e.session_id}/${e.stream_id}`,false,e);return;
  }
  if(e.event==='tts.event'){
    chip('tts-state',e.error?'合成错误 '+e.error:(phaseNames[e.phase]||e.phase),false);
    timeline(e,`TTS ${phaseNames[e.phase]||e.phase}${e.command_id?' · 命令 '+e.command_id:''}`);return;
  }
  if(e.event==='web.command'){
    const pending=state.pending.get(e.request_id);state.pending.delete(e.request_id);
    if(e.ok){$('command-feedback').textContent=e.action==='confirm_idle'?'已确认播放空闲，请先唤醒，再单独提问':'设备客户端已提交命令 '+e.result.command_id;
      if(pending?.action==='speak')message(pending.text,'手动播报','测试文字',e.request_id,true,e);
    }else $('command-feedback').textContent=e.error||'命令失败';
    timeline(e,`命令 ${e.action||''} · ${e.ok?'已提交':'失败'}`);return;
  }
  if(e.event==='command.ack')timeline(e,`板端 ACK · 命令 ${e.id}`);
  if(e.event==='vad.event'){
    state.vad=e;state.vadAt=performance.now();
    timeline(e,`VAD ${e.status} · faceId ${e.face_id||'—'}`);
  }
  if(e.event==='web.marker')timeline(e,`现场标记 · ${e.text}`);
  if(e.event==='protocol.payload_error')timeline(e,'板端数据解析错误');
}
let events;
function connectEvents(){
  events?.close();
  events=new EventSource('/events');lastEventAt=performance.now();
  events.onmessage=event=>{
    lastEventAt=performance.now();
    try{handle(JSON.parse(event.data));}catch(error){console.error('Invalid panel event',error);}
  };
  events.onerror=()=>{setWeb(false);clearCamera();};
}
connectEvents();
document.addEventListener('visibilitychange',()=>{
  if(document.hidden){events?.close();frameController?.abort();}
  else connectEvents();
});
window.addEventListener('pagehide',()=>{events?.close();frameController?.abort();});
async function command(action,text=''){
  const request_id=crypto.randomUUID();
  if(state.pending.size>=32){$('command-feedback').textContent='待处理命令过多，请等待';return false;}
  if(action!=='marker')state.pending.set(request_id,{action,text,deadline:performance.now()+10000});
  try{
    const response=await fetch('/api/command',{method:'POST',headers:{'Content-Type':'application/json'},signal:AbortSignal.timeout(4000),body:JSON.stringify({action,text,request_id})});
    const result=await response.json();if(!response.ok)throw new Error(result.error||'请求失败');
    if(action==='marker')$('command-feedback').textContent='已记录现场标记';
    return true;
  }catch(error){state.pending.delete(request_id);$('command-feedback').textContent=error.message;return false;}
}
$('speak-form').addEventListener('submit',async event=>{
  event.preventDefault();
  const input=$('tts-text'), original=input.value, text=original.trim();
  if(!text||$('speak').disabled)return;
  input.value='';
  const sent=await command('speak',text);
  if(!sent&&!input.value)input.value=original;
});
$('tts-text').addEventListener('keydown',event=>{
  if(event.key!=='Enter'||event.shiftKey||event.isComposing||event.keyCode===229)return;
  event.preventDefault();
  if(!$('speak').disabled)$('speak-form').requestSubmit();
});
$('stop').onclick=()=>command('stop');
$('confirm-idle').onclick=()=>command('confirm_idle');
document.querySelectorAll('[data-marker]').forEach(button=>button.onclick=()=>command('marker',button.dataset.marker));
$('clear').onclick=()=>{document.querySelectorAll('.message').forEach(el=>el.remove());state.messageKeys.clear();$('conversation-empty').hidden=false;};
function svgElement(name,attrs,text){
  const element=document.createElementNS('http://www.w3.org/2000/svg',name);
  for(const [key,value] of Object.entries(attrs))element.setAttribute(key,value);
  if(text!==undefined)element.textContent=text;
  return element;
}
function speakerMatch(faces){
  const vad=state.vad, id=String(vad?.face_id??'');
  $('face-ids').textContent=faces.length?faces.map(f=>String(f.track_id)).join('、'):'—';
  $('vad-face').textContent=id||'—';$('vad-status').textContent=vad?.status??'—';
  let text='等待语音数据', matched=null;
  if(!state.web||!state.control)text='连接中断 · 目标未知';
  else if(vad){
    if(vad.epoch!==state.controlEpoch||performance.now()-state.vadAt>2000)text='VAD 已过期 · 目标未知';
    else if(!/^\d+$/.test(id))text='faceId 无效 · 目标未知';
    else if(!faces.length)text='无新鲜人脸 · 目标未知';
    else if(faces.filter(f=>String(f.track_id)===id).length===1){matched=id;text=`已匹配 ID ${id} · 最近语音目标`;}
    else text=`未匹配 faceId ${id} · 目标未知`;
  }
  $('speaker-match').textContent=text;$('speaker-match').className=matched===null?'':'matched';
  return matched;
}
function draw(){
  if(!state.imageUrl){speakerMatch([]);return;}
  if(performance.now()-state.imageAt>1500){clearCamera();$('frame-state').textContent='图像已过期 · 正在重连';return;}
  const e=state.faces;
  const fresh=e&&e.epoch===state.imageEpoch&&performance.now()-state.facesAt<500&&Math.abs(e.server_ms-state.imageServerMs)<350;
  const faces=fresh?e.faces:[];
  const speaker=speakerMatch(faces);
  $('face-count').textContent=fresh?`检测到 ${faces.length} 张人脸`:'人脸检测已过期 / 等待新数据';
  if(fresh&&faces.length){const face=faces[0];$('face-info').textContent=`ID ${face.track_id} · 偏差 ${face.offset_px.map(v=>Math.round(v)).join(', ')} px`;}else $('face-info').textContent='坐标：右 / 下为正';
  const key=(fresh?`${e.epoch}/${e.frame_index}/${e.server_ms}`:'stale')+`/${speaker}`;
  if(key===overlayKey)return;
  overlayKey=key;overlay.replaceChildren();
  if(!fresh)return;
  overlay.setAttribute('viewBox',`0 0 ${e.image_width} ${e.image_height}`);
  for(const face of faces){
    const selected=String(face.track_id)===speaker, color=selected?'#ffce57':'#78f2ba';
    const [x,y,w,h]=face.box;
    overlay.append(svgElement('rect',{x,y,width:w,height:h,fill:'none',stroke:color,'stroke-width':selected?5:3}));
    overlay.append(svgElement('text',{x:x+4,y:Math.max(22,y-8),fill:color,'font-size':22,'font-family':'sans-serif',stroke:'#153e2d','stroke-width':.6},`ID ${face.track_id}${selected?' · 语音目标':''}`));
  }
}
function loadImage(url,signal){
  return new Promise((resolve,reject)=>{
    const finish=error=>{
      camera.removeEventListener('load',loaded);camera.removeEventListener('error',failed);signal.removeEventListener('abort',aborted);
      error?reject(error):resolve();
    };
    const loaded=()=>finish();
    const failed=()=>finish(new Error('Invalid camera image'));
    const aborted=()=>finish(new DOMException('Image request timed out','AbortError'));
    if(signal.aborted){aborted();return;}
    camera.addEventListener('load',loaded,{once:true});camera.addEventListener('error',failed,{once:true});signal.addEventListener('abort',aborted,{once:true});
    camera.src=url;
  });
}
async function frames(){
  let nextUrl=null,timeout;
  try{
    if(document.hidden)return;
    frameController=new AbortController();
    timeout=setTimeout(()=>frameController?.abort(),1800);
    const response=await fetch('/frame.jpg',{cache:'no-store',signal:frameController.signal});
    const seq=Number(response.headers.get('X-Frame-Seq'));
    if(!response.ok||seq===state.imageSeq){await response.body?.cancel();return;}
    const blob=await response.blob();
    nextUrl=URL.createObjectURL(blob);
    await loadImage(nextUrl,frameController.signal);
    const previous=state.imageUrl;
    state.imageUrl=nextUrl;nextUrl=null;
    if(previous)URL.revokeObjectURL(previous);
    state.imageSeq=seq;state.imageEpoch=Number(response.headers.get('X-Frame-Epoch'));
    state.imageServerMs=Number(response.headers.get('X-Received-Ms'));state.imageAt=performance.now();
    camera.hidden=false;$('camera-empty').hidden=true;
    $('frame-meta').textContent=`${camera.naturalWidth} × ${camera.naturalHeight}`;$('frame-state').textContent=`LIVE · ${seq}`;
  }catch(error){
    if(state.imageUrl)camera.src=state.imageUrl;
  }finally{
    clearTimeout(timeout);frameController=null;
    if(nextUrl)URL.revokeObjectURL(nextUrl);
    try{draw();}catch(error){clearCamera();}
    setTimeout(frames,document.hidden?500:150);
  }
}
// Freshness checks must run even when a network request or image decode is pending.
setInterval(()=>{
  if(document.hidden)return;
  try{draw();}catch(error){clearCamera();}
  if(performance.now()-lastEventAt>6500){setWeb(false);connectEvents();}
  for(const [id,pending] of state.pending){
    if(pending.deadline<performance.now()){state.pending.delete(id);$('command-feedback').textContent='命令反馈超时，请查看事件时间线';}
  }
},250);
frames();
