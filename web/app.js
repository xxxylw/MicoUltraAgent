'use strict';
const $ = id => document.getElementById(id);
const state = {control:false, web:false, faces:null, facesAt:0, bitmap:null, imageAt:0,
  imageEpoch:null, imageServerMs:0, imageSeq:0, messageKeys:new Set(), pending:new Map()};
const canvas=$('camera'), ctx=canvas.getContext('2d');
const phaseNames={submitted:'已提交 · 等待反馈',stop_submitted:'停止指令已提交',synthesis_started:'合成开始',synthesis_ended:'合成结束 · 播放待确认'};
function chip(id,text,good){$(id).textContent=text;$(id).className='chip '+(good?'good':'');}
function controls(){ $('speak').disabled=$('stop').disabled=!(state.web&&state.control); }
function setWeb(connected){state.web=connected;$('web-state').textContent=connected?'面板已连接':'面板连接中断';$('web-state').className='status '+(connected?'good':'bad');controls();}
function clearCamera(){if(state.bitmap)state.bitmap.close();state.bitmap=null;state.faces=null;ctx.clearRect(0,0,canvas.width,canvas.height);$('camera-empty').hidden=false;$('frame-state').textContent='暂无新图像';$('face-count').textContent='等待新的人脸数据';}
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
    setWeb(Boolean(e.alive));state.control=false;
    for(const connection of Object.values(e.connections))handle(connection);
    for(const item of e.history)handle(item);
    if(e.partial)handle(e.partial);
    if(e.faces)handle(e.faces);
    controls();return;
  }
  if(e.event==='web.disconnected'){setWeb(false);state.control=false;chip('control-state','语音 · 连接失效',false);chip('video-state','视觉 · 连接失效',false);$('partial').textContent='—';clearCamera();return;}
  if(e.event==='board.connection'){
    if(e.channel==='control'){state.control=Boolean(e.ready);chip('control-state',e.ready?'语音 · 已连接':'语音 · 未连接',e.ready);if(!e.ready){$('partial').textContent='—';$('asr-state').textContent='连接中断';}}
    if(e.channel==='faces'){chip('video-state',e.ready?'视觉 · 已连接':'视觉 · 未连接',e.ready);clearCamera();}
    controls();return;
  }
  if(e.event==='faces.frame'){state.faces=e;state.facesAt=performance.now();return;}
  if(e.event==='asr.partial'){$('partial').textContent=e.text||'—';$('asr-state').textContent='PARTIAL';return;}
  if(e.event==='asr.final'){
    $('partial').textContent='—';$('asr-state').textContent='本轮已结束';
    message(e.text,'用户',e.final_reason==='text_idle_timeout'?'Final · 空闲 500ms':'Final · 板端结束',`${e.epoch}/${e.session_id}/${e.stream_id}`,false,e);return;
  }
  if(e.event==='tts.event'){
    chip('tts-state',e.error?'合成错误 '+e.error:(phaseNames[e.phase]||e.phase),false);
    timeline(e,`TTS ${phaseNames[e.phase]||e.phase}${e.command_id?' · 命令 '+e.command_id:''}`);return;
  }
  if(e.event==='web.command'){
    const pending=state.pending.get(e.request_id);state.pending.delete(e.request_id);
    if(e.ok){$('command-feedback').textContent='设备客户端已提交命令 '+e.result.command_id;
      if(pending?.action==='speak')message(pending.text,'手动播报','测试文字',e.request_id,true,e);
    }else $('command-feedback').textContent=e.error||'命令失败';
    timeline(e,`命令 ${e.action||''} · ${e.ok?'已提交':'失败'}`);return;
  }
  if(e.event==='command.ack')timeline(e,`板端 ACK · 命令 ${e.id}`);
  if(e.event==='vad.event')timeline(e,`VAD ${e.status} · faceId ${e.face_id||'—'}`);
  if(e.event==='web.marker')timeline(e,`现场标记 · ${e.text}`);
  if(e.event==='protocol.payload_error')timeline(e,'板端数据解析错误');
}
const events=new EventSource('/events');
events.onmessage=event=>{try{handle(JSON.parse(event.data));}catch(error){console.error('Invalid panel event',error);}};
events.onerror=()=>{setWeb(false);clearCamera();};
async function command(action,text=''){
  const request_id=crypto.randomUUID();
  if(state.pending.size>=32){$('command-feedback').textContent='待处理命令过多，请等待';return false;}
  if(action!=='marker')state.pending.set(request_id,{action,text});
  try{
    const response=await fetch('/api/command',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({action,text,request_id})});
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
document.querySelectorAll('[data-marker]').forEach(button=>button.onclick=()=>command('marker',button.dataset.marker));
$('clear').onclick=()=>{document.querySelectorAll('.message').forEach(el=>el.remove());state.messageKeys.clear();$('conversation-empty').hidden=false;};
function draw(){
  if(!state.bitmap)return;
  if(performance.now()-state.imageAt>1500){clearCamera();$('frame-state').textContent='图像已过期';return;}
  ctx.drawImage(state.bitmap,0,0,canvas.width,canvas.height);
  const e=state.faces;
  const fresh=e&&e.epoch===state.imageEpoch&&performance.now()-state.facesAt<500&&Math.abs(e.server_ms-state.imageServerMs)<350;
  const faces=fresh?e.faces:[];
  $('face-count').textContent=fresh?`检测到 ${faces.length} 张人脸`:'人脸检测已过期 / 等待新数据';
  if(fresh&&faces.length){const face=faces[0];$('face-info').textContent=`ID ${face.track_id} · 偏差 ${face.offset_px.map(v=>Math.round(v)).join(', ')} px`;}else $('face-info').textContent='坐标：右 / 下为正';
  for(const face of faces){
    const [x,y,w,h]=face.box, sx=canvas.width/e.image_width,sy=canvas.height/e.image_height;
    ctx.strokeStyle='#78f2ba';ctx.lineWidth=Math.max(2,canvas.width/450);ctx.strokeRect(x*sx,y*sy,w*sx,h*sy);
    ctx.font=`${Math.max(16,canvas.width/65)}px sans-serif`;const label=` ID ${face.track_id} `;const tw=ctx.measureText(label).width;
    ctx.fillStyle='#78f2ba';ctx.fillRect(x*sx,Math.max(0,y*sy-28),tw,28);ctx.fillStyle='#153e2d';ctx.fillText(label,x*sx,Math.max(20,y*sy-7));
  }
}
async function frames(){
  try{
    const response=await fetch('/frame.jpg',{cache:'no-store'});
    if(response.ok){
      const seq=Number(response.headers.get('X-Frame-Seq'));
      if(seq!==state.imageSeq){
        const bitmap=await createImageBitmap(await response.blob());
        if(state.bitmap)state.bitmap.close();state.bitmap=bitmap;state.imageSeq=seq;
        state.imageEpoch=Number(response.headers.get('X-Frame-Epoch'));state.imageServerMs=Number(response.headers.get('X-Received-Ms'));state.imageAt=performance.now();
        canvas.width=bitmap.width;canvas.height=bitmap.height;$('camera-empty').hidden=true;
        $('frame-meta').textContent=`${bitmap.width} × ${bitmap.height}`;$('frame-state').textContent=`LIVE · ${seq}`;
      }
    }
  }catch(error){/* A stale frame is cleared by the age check below. */}
  draw();setTimeout(frames,100);
}
frames();
