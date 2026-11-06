import {FaceEngine,STATES} from './engine.mjs';
import {PresentationReceiver} from './protocol.mjs';
const elements=Object.fromEntries(['face','left','right','mouth','preview','states','fault','expression-step'].map(k=>[k,document.getElementById(k)]));
const options=new URLSearchParams(location.search);
const endpoint=options.get('endpoint');
let socket=null,generation=0,retry=null,attempt=0,pendingAck=false,frameRequest=null,lastFrame=-Infinity;
let engine,receiver=new PresentationReceiver(),previewGaze={x:0,y:0};
let visible=!document.hidden,stopped=false;
const metrics={frames:0,longFrames:0,maxIntervalMs:0,state:'error',connected:false};
const now=()=>performance.now();
function paint(frame) {
  for(const k of ['left','right','mouth']) if(elements[k].getAttribute('d')!==frame[k])elements[k].setAttribute('d',frame[k]);
  elements.face.style.background=frame.background;
  elements.face.setAttribute('fill',frame.foreground);
}
function invalidateConnection() {
  ++generation;pendingAck=false;metrics.connected=false;
  if(socket){socket.onclose=socket.onmessage=socket.onerror=null;socket.close();socket=null;}
}
function scheduleReconnect() {
  if(retry!==null||stopped||!visible)return;
  const delay=Math.min(10000,400*2**Math.min(attempt++,5))*(0.8+Math.random()*0.4);
  retry=setTimeout(()=>{retry=null;connect();},delay);
}
function connect() {
  if(!endpoint||stopped||!visible)return;
  invalidateConnection();receiver.resetConnection();connectionAt=now();const id=generation;
  try {
    const url=new URL(endpoint);
    if(!['ws:','wss:'].includes(url.protocol)||url.username||url.password)throw Error('Invalid display endpoint');
    const ws=new WebSocket(url.href);socket=ws;
    ws.onopen=()=>{if(id!==generation)return;metrics.connected=true;};
    ws.onmessage=event=>{
      if(id!==generation)return;
      const value=receiver.accept(event.data,now());if(!value)return;
      attempt=0;engine.setState(value.state,now());engine.setGaze(value.gaze,now());pendingAck=true;
    };
    ws.onerror=()=>{if(id===generation)ws.close();};
    ws.onclose=()=>{if(id!==generation)return;metrics.connected=false;socket=null;scheduleReconnect();};
  } catch { metrics.connected=false;scheduleReconnect(); }
}
function frame(time) {
  frameRequest=null;if(stopped||!visible)return;
  if(time-lastFrame>=1000/30-0.5) {
    if(lastFrame!==-Infinity) {
      const gap=time-lastFrame;metrics.maxIntervalMs=Math.max(metrics.maxIntervalMs,gap);
      if(gap>55)metrics.longFrames++;
    }
    lastFrame=time;
    if(endpoint&&receiver.expired(time)) {
      engine.setState('error',time);engine.setGaze(null,time);pendingAck=false;
      // A peer can keep TCP alive while never publishing an initial snapshot.
      if(time-connectionAt>5000){invalidateConnection();connectionAt=time;scheduleReconnect();}
    }
    const draw=engine.sample(time);paint(draw);metrics.frames++;metrics.state=draw.state;
    metrics.expression=draw.expression;metrics.referenceExpression=draw.referenceExpression;metrics.expressionIntervalMs=draw.intervalMs;metrics.expressionRemainingMs=draw.remainingMs;metrics.stepIndex=draw.stepIndex;metrics.stepCount=draw.stepCount;
    if(!endpoint)elements['expression-step'].textContent=`${draw.referenceExpression?"expression-"+draw.referenceExpression+" · ":""}${draw.expression} · ${draw.stepIndex+1}/${draw.stepCount}${draw.intervalMs?" · "+(draw.intervalMs/1000).toFixed(1)+"s":""}`;
    if(pendingAck&&socket?.readyState===WebSocket.OPEN&&!receiver.expired(time)) {
      try { socket.send(JSON.stringify(receiver.ack())); }
      catch { socket.close(); }
      pendingAck=false;
    }
  }
  frameRequest=requestAnimationFrame(frame);
}
let connectionAt=now();
function resume() {
  visible=true;if(!engine||stopped)return;lastFrame=-Infinity;
  if(endpoint){receiver.deadline=-Infinity;connectionAt=now();connect();}
  if(frameRequest===null)frameRequest=requestAnimationFrame(frame);
}
function pause() {
  visible=false;invalidateConnection();clearTimeout(retry);retry=null;
  if(frameRequest!==null)cancelAnimationFrame(frameRequest);frameRequest=null;
}
window.addEventListener('mico-pause',pause);
window.addEventListener('mico-resume',()=>{if(engine&&!stopped)resume();});
document.addEventListener('visibilitychange',()=>document.hidden?pause():resume());
window.addEventListener('pagehide',()=>{stopped=true;pause();});
window.addEventListener('pageshow',event=>{if(event.persisted){stopped=false;resume();}});
try {
  const response=await fetch('face.json');if(!response.ok)throw Error('Face unavailable');
  engine=new FaceEngine(await response.json(),now());
  if(endpoint)engine.setState('error',now());
  else {
    elements.preview.hidden=false;
    for(const state of STATES) {
      const button=document.createElement('button');button.textContent=state;button.dataset.state=state;
      button.onclick=()=>{
        engine.setState(state,now());
        for(const b of elements.states.children)b.setAttribute('aria-pressed',String(b===button));
      };
      elements.states.append(button);
    }
    document.addEventListener('keydown',event=>{
      const axes={ArrowLeft:['x',-0.15],ArrowRight:['x',0.15],ArrowUp:['y',-0.15],ArrowDown:['y',0.15]};
      if(event.key===' '){previewGaze={x:0,y:0};engine.setGaze(null,now());}
      else if(axes[event.key]) {const [axis,delta]=axes[event.key];previewGaze[axis]=Math.max(-1,Math.min(1,previewGaze[axis]+delta));engine.setGaze(previewGaze,now());}
      else return;event.preventDefault();
    });
  }
  // Read-only diagnostics for Android log inspection and isolated browser verification.
  window.micoDisplay={getMetrics:()=>({...metrics}),getSnapshot:()=>receiver.current};
  if(visible)resume();
} catch(error) {elements.fault.hidden=false;console.error('ExpressionRenderer initialization failed',error);}
