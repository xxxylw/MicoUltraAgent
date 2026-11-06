'use strict';
const $ = id => document.getElementById(id);
const state = {control:false, web:false, faces:null, facesAt:0, imageUrl:null, imageAt:0,
  modelTurn:null, agent:null, agentName:"MICO", modelText:"", imageEpoch:null, imageServerMs:0, imageSeq:0, vad:null, vadAt:0, controlEpoch:null,
  messageKeys:new Set(), messageNodes:new Map(), pending:new Map()};
const camera=$('camera'), overlay=$('face-overlay');
let frameController=null, lastEventAt=performance.now(), overlayKey='';
const phaseNames={submitted:'已提交 · 等待反馈',stop_submitted:'停止指令已提交',synthesis_started:'合成开始',synthesis_ended:'合成结束 · 播放待确认'};
function chip(id,text,good){$(id).textContent=text;$(id).className='chip '+(good?'good':'');}
function controls(){
  $('speak').disabled=$('stop').disabled=!(state.web&&state.control);
  if(state.agent?.playback_recovery && state.agent.playback_recovery!=='inactive')$('speak').disabled=true;
  $('confirm-idle').disabled=!(state.web&&state.control)||Boolean(state.agent?.model_generating)||['pending','playing'].includes(state.agent?.playback);
}
function setWeb(connected){state.web=connected;$('web-state').textContent=connected?'面板已连接':'面板连接中断';$('web-state').className='status '+(connected?'good':'bad');controls();}
function clearCamera(){
  if(state.imageUrl)URL.revokeObjectURL(state.imageUrl);
  state.imageUrl=null;state.imageSeq=0;state.faces=null;overlayKey='';
  camera.removeAttribute('src');camera.hidden=true;overlay.replaceChildren();
  $('camera-empty').hidden=false;$('frame-state').textContent='暂无新图像';$('face-count').textContent='等待新的人脸数据';
  speakerMatch([]);
}
function timeLabel(event){return typeof event.elapsed_ms==='number'?(event.elapsed_ms/1000).toFixed(3)+'s':new Date().toLocaleTimeString('zh-CN',{hour12:false});}
function message(text,label,badge,key,manual=false,event={},update=false){
  let item=state.messageNodes.get(key);
  if(item){
    if(update){item.querySelector('.bubble').textContent=text;item.querySelector('.badge').textContent=badge;item.querySelector('b').textContent=label;}
    return item;
  }
  state.messageKeys.add(key);$('conversation-empty').hidden=true;
  item=document.createElement('div');item.className='message user'+(manual?' manual':'');item.dataset.key=key;item.dataset.avatar=manual?'测':'我';
  const head=document.createElement('div');head.className='message-head';
  const name=document.createElement('b');name.textContent=label;
  const stamp=document.createElement('span');stamp.textContent=timeLabel(event);
  const tag=document.createElement('span');tag.className='badge';tag.textContent=badge;
  head.append(name,stamp,tag);const bubble=document.createElement('div');bubble.className='bubble';bubble.textContent=text||'（空识别结果）';item.append(head,bubble);$('messages').append(item);
  state.messageNodes.set(key,item);
  while($('messages').querySelectorAll('.message').length>100){const oldest=$('messages').querySelector('.message');state.messageKeys.delete(oldest.dataset.key);state.messageNodes.delete(oldest.dataset.key);oldest.remove();}
  $('messages').scrollTop=$('messages').scrollHeight;
  return item;
}
function modelMessage(e,text,badge){
  const item=message(text,state.agent?.name||state.agentName,badge,`model/${e.turn_id}`,false,e,true);
  item.classList.remove('user');item.classList.add('assistant');item.dataset.avatar=Array.from(state.agent?.name||state.agentName)[0]||'M';item.dataset.turn=String(e.turn_id);
  $('messages').scrollTop=$('messages').scrollHeight;
  return item;
}
function modelBadge(turn,text){
  const item=state.messageNodes.get(`model/${turn}`);
  if(item)item.querySelector('.badge').textContent=text;
}
function showAgent(e){
  const names={idle:'等待唤醒',listening:'等待你的问题',thinking:'正在组织回答',speaking:'正在播报',error:'对话需要处理'};
  const hints={playback_recovering:'正在恢复语音服务，稍后即可唤醒。',playback_recovered:'语音已就绪，可以唤醒。',playback_recovery_retrying:'语音服务恢复中，正在重试。',playback_recovery_failed:'语音服务暂未就绪，将自动重试；请检查板端服务。',wake_detected:'已听到唤醒，正在准备回应。',greeting_completed:'已回应唤醒，请说出你的问题。',wake_timeout:'等待提问超时，请重新唤醒。',model_requested:'已收到问题，正在生成回答。',speech_submitted:'回答已提交播报，等待播放开始。',playback_begin:'正在播报，模型可能仍在生成后续内容。',answer_completed:'回答已播完，可以直接继续提问。',conversation_ended:'本次对话已结束，需要时请重新唤醒。',playback_unknown:'回答文字可继续显示，播报需先确认设备空闲。',connected_playback_unknown:'语音已连接，请先确认设备当前没有播报。',control_disconnected:'设备语音连接中断，正在等待恢复。',operator_confirmed_idle:'播报已就绪，请先唤醒，再单独提问。',manual_stop:'已请求停止，旧回答已取消。',manual_speech:'正在进行手动播报测试。'};
  const errors={model_http_error:'模型接口返回错误，请检查配置与额度。',model_timeout:'模型请求超时，请重新唤醒后提问。',model_tls_failed:'模型连接的证书校验失败。',model_connect_failed:'暂时无法连接模型服务。',model_invalid_stream:'模型返回的流式数据无法处理。',playback_begin_timeout:'未收到播放开始反馈。',playback_end_timeout:'未收到播放完成反馈。',synthesis_failed:'设备语音合成失败。'};
  $('conversation-title').textContent=`与 ${e.name} 对话`;
  $('agent-state').textContent=e.enabled?(names[e.phase]||e.phase):'对话未启用';
  const http=e.reason?.match(/^model_http_(\d{3})$/);
  const httpHint=http?`模型接口返回 HTTP ${http[1]}：${({'400':'请求参数有误','401':'密钥无效或未授权','403':'没有模型访问权限','429':'请求限流或额度不足'})[http[1]]||'服务暂时不可用'}。`:'';
  $('dialogue-help').textContent=e.enabled?(e.greeting&&e.reason==='model_requested'?'正在生成唤醒回复。':hints[e.reason]||errors[e.reason]||httpHint||'请先唤醒，再说出问题。'):'请在本地配置中启用模型后重启服务。';
  $('wake-hint').textContent=`说“你好 ${e.name}”“Hi ${e.name}”或“Hello ${e.name}”唤醒，等回复后再提问；每次回答后可继续追问，等待 ${Math.round((e.wake_timeout_ms||15000)/1000)} 秒无人提问后需重新唤醒。${e.wake_aliases?.length?` 也接受识别为 ${e.wake_aliases.join(" / ")}。`:""}`;
  $('model-state').textContent=e.enabled?e.model||'模型已启用':'模型未启用';
  $('model-text').textContent=e.enabled?`待播短句 ${e.queued_sentences||0} · ${e.model_generating?'文字生成中':e.playback_recovery&&e.playback_recovery!=='inactive'?'语音恢复中':e.requires_idle_confirmation?'播放状态待确认':e.playback==='playing'?'播放中':'等待下一步'}`:'等待模型配置。';
  $('playback-notice').hidden=!(e.enabled&&e.requires_idle_confirmation);
  controls();
}

function clearMessages(){
  $('messages').querySelectorAll('.message').forEach(el=>el.remove());
  state.messageKeys.clear();state.messageNodes.clear();$('conversation-empty').hidden=false;
}

function timeline(e,text){const li=document.createElement('li');li.textContent=`${timeLabel(e)}  ${text}`;$('timeline').prepend(li);while($('timeline').children.length>80)$('timeline').lastChild.remove();}
function handle(e){
  if(e.event==='web.snapshot'){
    // Rebuild from the authoritative snapshot; turn IDs can repeat after a restart.
    clearMessages();$('timeline').replaceChildren();
    setWeb(Boolean(e.alive));state.control=false;state.vad=null;state.agent=null;state.modelTurn=null;state.modelText="";
    state.agentName=e.agent?.name||state.agentName;
    for(const connection of Object.values(e.connections))handle(connection);
    for(const item of e.history)handle(item);
    if(e.partial)handle(e.partial);
    if(e.faces)handle(e.faces);
    if(e.agent)handle(e.agent);
    if(e.vision)handle(e.vision);
    if(e.robot)handle(e.robot);
    if(e.model&&(!e.agent||e.model.turn_id===e.agent.turn_id)){
      const completed=['answer_completed','greeting_completed','conversation_ended'].includes(e.agent?.reason);
      state.modelTurn=completed?null:e.model.turn_id;state.modelText=e.model.text;
      modelMessage(e.model,e.model.text,completed?'播报完成':e.model.done?'生成完成 · 播放状态见上方':'正在生成');
    }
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
    const previous=state.agent;
    state.agent=e;state.agentName=e.name;
    if(e.phase==='error')modelBadge(state.modelTurn,'异常结束');
    else if(['answer_completed','conversation_ended'].includes(e.reason)){modelBadge(e.turn_id,'播报完成');state.modelTurn=null;state.modelText='';}
    else if(e.phase==='speaking')modelBadge(e.turn_id,e.model_generating?'生成并播报中':'正在播报');
    if(previous&&previous.turn_id!==e.turn_id&&state.modelTurn!==null)modelBadge(state.modelTurn,e.phase==='error'?'异常结束':'已停止');
    if(e.phase==='listening'||e.phase==='error'){state.modelTurn=null;state.modelText='';}
    showAgent(e);return;
  }
  if(e.event==='agent.input'){
    const badges={wake:'唤醒 · 已请求回复',interrupt:'打断旧回答 · 已请求回复',question:'已提交问题',ignored_busy:'未处理 · 正在回答',ignored_asleep:'未唤醒 · 仅记录',robot_confirm:'已确认动作',robot_cancel:'已取消待确认动作',robot_stop:'已请求停止机器人'};
    const item=message(e.text,'你',badges[e.kind]||'已识别',`${e.epoch}/${e.session_id}/${e.stream_id}`,false,e,true);
    item.classList.toggle('ignored',e.kind.startsWith('ignored'));
    if(e.kind==='ignored_asleep')$('dialogue-help').textContent=`尚未识别到完整唤醒短语，请先说“你好 ${state.agentName}”，再另说问题。`;
    if(e.kind==='ignored_busy')$('dialogue-help').textContent=`正在回答中；说“你好 ${state.agentName}”可以打断。`;
    return;
  }
  if(e.event==='vision.snapshot'){
    const image=e.image||{};
    const reasons={disabled:'开关关闭',greeting:'唤醒招呼不附图',no_fresh_frame:'没有可用的新鲜画面',stale_frame:'画面已过期',awaiting_tool:'图片工具尚未调用',tool_requested:'模型已请求图片'};
    $('vision-status').textContent=image.attached?`图片工具已提供快照 · ${image.width}×${image.height} · 提问时帧龄 ${image.age_ms_at_question}ms`:`本次未附图 · ${reasons[image.reason]||image.reason||'暂无画面'}`;
    return;
  }
  if(e.event==='robot.task'||e.event==='robot.confirmation'){
    const labels={accepted:'已受理',preparing:'启动准备',accepted_by_device:'设备已接受',running:'执行中',succeeded:'已完成',failed:'失败',stopping:'正在停止',cancelled:'已取消',unknown:'结果未知',pending_confirmation:'等待确认'};
    const result=e.result||e;
    timeline(e,`${(result.mode||e.mode)==='simulated'?'模拟机器人任务':'机器人任务'} · ${result.target||result.task_id||''} · ${labels[result.state]||result.state||result.error||'状态更新'}${result.reason?' · '+result.reason:''}`);return;
  }
  if(e.event==='agent.notice'){
    message(e.text,state.agentName,'正在查询',`notice/${e.turn_id}`,false,e);return;
  }
  if(e.event==='model.repair'){
    timeline(e,'模型返回了非标准工具标记，已拦截并重试');return;
  }
  if(e.event==='agent.step'){
    timeline(e,`模型步骤 ${e.step} · ${e.planning?'查询阶段':'回答阶段'}`);return;
  }
  if(e.event==='tool.started'||e.event==='tool.result'){
    const status=e.event==='tool.started'?'查询中':e.result?.ok?'完成':`失败 · ${e.result?.error||'unknown'}`;
    timeline(e,`工具 ${e.name} · ${status}${e.result?' · '+JSON.stringify(e.result):''}`);return;
  }
  if(e.event==='model.delta'){
    if(state.agent&&e.turn_id!==state.agent.turn_id)return;
    if(state.modelTurn!==e.turn_id){state.modelTurn=e.turn_id;state.modelText='';}
    state.modelText=(state.modelText+e.text).slice(-32768);
    modelMessage(e,state.modelText,state.agent?.playback==='playing'?'生成并播报中':'正在生成');return;
  }
  if(e.event==='model.done'){
    if(state.agent&&e.turn_id!==state.agent.turn_id)return;
    state.modelTurn=e.turn_id;state.modelText=e.text;
    modelMessage(e,e.text,state.agent?.playback==='playing'?'正在播报':'生成完成 · 等待播报');return;
  }
  if(e.event==='model.cancelled'){
    if(e.text)modelMessage(e,e.text,'已停止');
    modelBadge(e.turn_id,'已停止');return;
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
    if(!e.text){timeline(e,'空识别结果');return;}
    message(e.text,'你',e.final_reason==='text_idle_timeout'?'Final · 文字空闲':'Final · 板端结束',`${e.epoch}/${e.session_id}/${e.stream_id}`,false,e);return;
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
    controls();timeline(e,`命令 ${e.action||''} · ${e.ok?'已提交':'失败'}`);return;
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
  controls();
  try{
    const response=await fetch('/api/command',{method:'POST',headers:{'Content-Type':'application/json'},signal:AbortSignal.timeout(4000),body:JSON.stringify({action,text,request_id})});
    const result=await response.json();if(!response.ok)throw new Error(result.error||'请求失败');
    if(action==='marker')$('command-feedback').textContent='已记录现场标记';
    return true;
  }catch(error){state.pending.delete(request_id);controls();$('command-feedback').textContent=error.message;return false;}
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
$('clear').onclick=clearMessages;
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
