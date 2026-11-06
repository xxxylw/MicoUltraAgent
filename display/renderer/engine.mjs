// Original geometry and playback implementation; no upstream runtime dependency.
export const STATES = Object.freeze(['idle', 'listening', 'thinking', 'speaking', 'working', 'error']);
const clamp = (v, a, b) => Math.max(a, Math.min(b, v));
const radians = v => v * Math.PI / 180;
const fields = ['leftOpen', 'rightOpen', 'leftWidth', 'rightWidth', 'spacing', 'leftY', 'rightY', 'leftTilt', 'rightTilt', 'yaw', 'pitch', 'roll', 'smile', 'mouthOpen'];
const blend = (a, b, t) => t<=0?{...a}:t>=1?{...b}:Object.fromEntries(fields.map(k => [k, a[k] + (b[k] - a[k]) * t]));
const ease = t => { t = clamp(t, 0, 1); return t * t * (3 - 2 * t); };
const dot = (a, b) => a.reduce((s, x, i) => s + x * b[i], 0);

export function validateDefinition(d) {
  if (!d || d.version !== 1 || d.theme !== 'mico-face-v1') throw Error('Unsupported face definition');
  const a = d.avatar;
  const limits = {focalLength:[3,10], eyeWidth:[0.05,0.5], eyeHeight:[0.05,0.8], eyeSpacing:[0.3,1.2],
    eyeY:[-0.5,0.3], mouthY:[0.1,0.6], mouthWidth:[0.1,0.6], mouthSmile:[0,0.2], mouthThickness:[0.01,0.1]};
  if (!a || !Array.isArray(a.radii) || a.radii.length !== 3 || a.radii.some(v => !Number.isFinite(v) || v < 0.5 || v > 1.2)) throw Error('Invalid surface');
  for (const [k,[lo,hi]] of Object.entries(limits)) if (!Number.isFinite(a[k]) || a[k] < lo || a[k] > hi) throw Error(`Invalid avatar ${k}`);
  for (const k of ['background','foreground']) if (!/^#[0-9a-f]{6}$/i.test(a[k])) throw Error('Invalid color');
  if (!d.expressions || typeof d.expressions !== 'object' || Object.keys(d.expressions).length > 64 ||
      STATES.some(state => !d.expressions[state])) throw Error('Missing expression library');
  for (const [key,e] of Object.entries(d.expressions)) {
    if (!/^[a-z][a-z0-9-]{0,63}$/.test(key)) throw Error('Invalid expression key');
    if (!e || fields.some(k => !Number.isFinite(e[k]))) throw Error('Missing expression');
    for (const k of ['leftOpen','rightOpen']) if (e[k] < 0.05 || e[k] > 1.4) throw Error('Invalid eye openness');
    for (const k of ['leftWidth','rightWidth','spacing']) if (e[k] < 0.5 || e[k] > 2.5) throw Error('Invalid eye scale');
    for (const k of ['leftY','rightY']) if (Math.abs(e[k]) > 0.25) throw Error('Invalid eye offset');
    for (const k of ['leftTilt','rightTilt','yaw','pitch','roll']) if (Math.abs(e[k]) > 40) throw Error('Invalid pose angle');
    if (Math.abs(e.smile) > 1.5 || e.mouthOpen < 0 || e.mouthOpen > 0.15) throw Error('Invalid mouth');
  }
  for (const state of STATES) {
    const anim=d.animations?.[state];
    if (!anim || !Number.isFinite(anim.transitionMs) || anim.transitionMs < 80 || anim.transitionMs > 1500 ||
        !Number.isFinite(anim.periodMs) || anim.periodMs < 200 || anim.periodMs > 20000 ||
        ['yawAmplitude','pitchAmplitude'].some(k => !Number.isFinite(anim[k]) || anim[k] < 0 || anim[k] > 5) ||
        !Number.isFinite(anim.mouthAmplitude) || anim.mouthAmplitude < 0 || anim.mouthAmplitude > 0.08) throw Error('Invalid animation');
    if (anim.steps !== undefined) {
      if (!Array.isArray(anim.steps) || !anim.steps.length || anim.steps.length > 32 || anim.playbackMode !== 'loop') throw Error('Invalid animation steps');
      if (anim.intervalRangeMs !== undefined && (!Array.isArray(anim.intervalRangeMs) || anim.intervalRangeMs.length!==2 ||
        anim.intervalRangeMs.some(v=>!Number.isInteger(v)) || anim.intervalRangeMs[0]<1000 ||
        anim.intervalRangeMs[1]>30000 || anim.intervalRangeMs[0]>anim.intervalRangeMs[1])) throw Error('Invalid expression interval range');
      if (anim.selectionMode!==undefined && !['sequence','shuffle'].includes(anim.selectionMode)) throw Error('Invalid expression selection mode');
      if (anim.startExpressions!==undefined && (!Array.isArray(anim.startExpressions) || !anim.startExpressions.length ||
        anim.selectionMode==='shuffle' || new Set(anim.startExpressions).size!==anim.startExpressions.length ||
        anim.startExpressions.some(key=>!anim.steps.some(s=>s.expression===key)))) throw Error('Invalid starting expressions');
      for (const step of anim.steps) {
        if (!step || typeof step.expression !== 'string' || !Object.prototype.hasOwnProperty.call(d.expressions,step.expression) ||
          !Number.isInteger(step.holdMs) || step.holdMs < 100 || step.holdMs > 30000 ||
          !Number.isInteger(step.transitionMs) || step.transitionMs < 80 || step.transitionMs > 1500 || (step.referenceExpression !== undefined && !/^[0-9]{2}$/.test(step.referenceExpression))) throw Error('Invalid animation step');
        if (anim.intervalRangeMs && anim.intervalRangeMs[0]<=step.transitionMs) throw Error('Expression interval must exceed transition');
      }
    }
  }
  return JSON.parse(JSON.stringify(d));
}

// Unit quaternion rotation: geometry really leaves the image plane.
export function orientation(yaw, pitch, roll) {
  const [y,p,r] = [yaw,pitch,roll].map(v => radians(v)/2);
  const cy=Math.cos(y),sy=Math.sin(y),cp=Math.cos(p),sp=Math.sin(p),cr=Math.cos(r),sr=Math.sin(r);
  return [cr*cp*cy+sr*sp*sy, cr*sp*cy+sr*cp*sy, cr*cp*sy-sr*sp*cy, sr*cp*cy-cr*sp*sy];
}
export function rotate([w,x,y,z], [a,b,c]) {
  const tx=2*(y*c-z*b),ty=2*(z*a-x*c),tz=2*(x*b-y*a);
  return [a+w*tx+y*tz-z*ty,b+w*ty+z*tx-x*tz,c+w*tz+x*ty-y*tx];
}
export function surfacePoint(x, y, radii) {
  const n=[Math.cos(y)*Math.sin(x),Math.sin(y),Math.cos(y)*Math.cos(x)];
  return {point:n.map((v,i)=>v*radii[i]),normal:n.map((v,i)=>v/radii[i])};
}
export function project(point, focalLength) {
  const scale=focalLength/(focalLength-point[2]);
  return [point[0]*scale,point[1]*scale];
}
export function projectedPath(points, q, avatar) {
  const vertices = points.map(([x,y]) => {
    const sample=surfacePoint(x,y,avatar.radii);
    const point=rotate(q,sample.point), normal=rotate(q,sample.normal);
    return {point, facing:dot(normal,[-point[0],-point[1],avatar.focalLength-point[2]])};
  });
  // Clip at the surface horizon, rather than projecting rear-facing facial parts.
  const visible=[];
  for(let i=0;i<vertices.length;i++) {
    const a=vertices[i],b=vertices[(i+1)%vertices.length];
    if(a.facing>0) visible.push(a.point);
    if((a.facing>0)!==(b.facing>0)) {
      const t=a.facing/(a.facing-b.facing);
      visible.push(a.point.map((v,j)=>v+(b.point[j]-v)*t));
    }
  }
  if(visible.length<3)return '';
  return visible.map((p,i)=>`${i?'L':'M'}${project(p,avatar.focalLength).map(v=>v.toFixed(5)).join(' ')}`).join('')+'Z';
}
function eyeOutline(cx,cy,width,height,tilt) {
  const radius=Math.min(width,height)/2, hx=width/2-radius,hy=height/2-radius;
  const a=radians(tilt),c=Math.cos(a),s=Math.sin(a),out=[];
  // Twelve segments per rounded corner keep the geometry small and stable.
  for(let corner=0;corner<4;corner++) {
    const centers=[[hx,-hy],[hx,hy],[-hx,hy],[-hx,-hy]];
    for(let j=0;j<=12;j++) {
      const t=-Math.PI/2+corner*Math.PI/2+j*Math.PI/24;
      const x=centers[corner][0]+radius*Math.cos(t),y=centers[corner][1]+radius*Math.sin(t);
      out.push([cx+x*c-y*s,cy+x*s+y*c]);
    }
  }
  return out;
}
function mouthOutline(a,p) {
  const top=[],bottom=[],count=32;
  for(let i=0;i<=count;i++) {
    const t=i/count,x=(t-0.5)*a.mouthWidth;
    const curve=4*t*(1-t),y=a.mouthY+a.mouthSmile*p.smile*curve;
    const thickness=a.mouthThickness/2+p.mouthOpen*curve;
    top.push([x,y-thickness]);bottom.push([x,y+thickness]);
  }
  const right=[],left=[],radius=a.mouthThickness/2;
  for(let i=1;i<=12;i++) {
    const angle=-Math.PI/2+i*Math.PI/12;
    right.push([a.mouthWidth/2+radius*Math.cos(angle),a.mouthY+radius*Math.sin(angle)]);
    left.push([-a.mouthWidth/2+radius*Math.cos(angle+Math.PI),a.mouthY+radius*Math.sin(angle+Math.PI)]);
  }
  return [...top,...right,...bottom.reverse(),...left];
}
// Stable hashed time blocks avoid a finite blink table and do not consume random state per frame.
function hash(value) { let x=value|0; x=Math.imul(x^(x>>>16),0x45d9f3b);x=Math.imul(x^(x>>>16),0x45d9f3b);return ((x^(x>>>16))>>>0)/4294967296; }
export function blinkAt(now, seed=19) {
  const block=Math.floor(now/6000),local=now-block*6000;
  const at=900+hash(block+seed)*3600, elapsed=local-at;
  const pulse=t => t<0||t>190?1:t<75?1-t/75:((t-75)/115);
  return Math.max(0.06,Math.min(pulse(elapsed),hash(block+seed+829)>0.8?pulse(elapsed-320):1));
}

// One bounded pulse per speech beat, with deterministic variation and silent beats.
// Sampling never draws new random values, so frame rate cannot change the motion.
export function speechEnvelopeAt(elapsed, periodMs, seed=73) {
  const beat=Math.floor(elapsed/periodMs),local=elapsed/periodMs-beat;
  const key=Math.imul(beat,17)+seed;
  if(hash(key+3)<0.12)return 0;
  const start=0.03+hash(key+7)*0.10,end=0.65+hash(key+11)*0.28;
  const peak=0.22+hash(key+19)*0.78;
  const progress=(local-start)/(end-start);
  if(progress<=0||progress>=1)return 0;
  const apex=0.28+hash(key+23)*0.22;
  return peak*(progress<apex?ease(progress/apex):1-ease((progress-apex)/(1-apex)));
}

// Bounded random-access schedule: shuffled complementary interval pairs keep each
// block duration known, while each interval is uniform within the configured range.
// This avoids accumulating timers or walking every previous step after a long pause.
function randomIntervals(count,min,max,seed,block) {
  const values=[];
  const base=seed^Math.imul(block,7919);
  for(let i=0;i<count/2;i++) {
    const value=min+Math.floor(hash(base+Math.imul(i,37))*(max-min+1));
    values.push(value,min+max-value);
  }
  for(let i=values.length-1;i>0;i--) {
    const j=Math.floor(hash(base+100003+Math.imul(i,53))*(i+1));
    [values[i],values[j]]=[values[j],values[i]];
  }
  return values;
}

function shuffledOrder(count,seed,bag) {
  const order=Array.from({length:count},(_,i)=>i);
  for(let i=count-1;i>0;i--) {
    const j=Math.floor(hash(seed+Math.imul(bag,9173)+Math.imul(i,97))*(i+1));
    [order[i],order[j]]=[order[j],order[i]];
  }
  return order;
}
function selectStep(timeline,occurrence,seed) {
  const count=timeline.steps.length;
  if(timeline.selectionMode==='shuffle') {
    if(count<3)return ((occurrence+Math.floor(hash(seed)*count))%count+count)%count;
    const bag=Math.floor(occurrence/count),slot=((occurrence%count)+count)%count;
    const order=shuffledOrder(count,seed,bag);
    // Swapping the first two never changes the last item, so the previous bag
    // can be checked without replaying earlier bags or keeping a growing history.
    if(bag>0 && order[0]===shuffledOrder(count,seed,bag-1)[count-1])
      [order[0],order[1]]=[order[1],order[0]];
    return order[slot];
  }
  const starts=timeline.startExpressions;
  const offset=starts?timeline.steps.findIndex(s=>s.expression===starts[Math.floor(hash(seed+571)*starts.length)]):0;
  return ((occurrence+offset)%count+count)%count;
}

export class FaceEngine {
  constructor(definition, now=0) {
    this.definition=validateDefinition(definition);
    this.timelines=Object.fromEntries(STATES.map(state=>{
      const steps=this.definition.animations[state].steps;
      return [state,steps?{steps,totalMs:steps.reduce((sum,s)=>sum+s.transitionMs+s.holdMs,0),
        range:this.definition.animations[state].intervalRangeMs,selectionMode:this.definition.animations[state].selectionMode,
        startExpressions:this.definition.animations[state].startExpressions,cache:null}:null];
    }));
    this.state='idle';this.at=now;this.origin=null;this.gaze=null;this.gazeFrom={x:0,y:0,mix:0};this.gazeAt=now;
  }
  setState(state,now) {
    if(!STATES.includes(state)||!Number.isFinite(now))throw Error('Invalid state');
    if(state===this.state)return false;
    this.origin=this.pose(now);this.at=now;this.state=state;return true;
  }
  setGaze(target,now) {
    if(target!==null&&(!target||['x','y'].some(k=>!Number.isFinite(target[k])||Math.abs(target[k])>1)))throw Error('Invalid gaze');
    if(JSON.stringify(target)===JSON.stringify(this.gaze))return;
    this.gazeFrom=this.look(now);this.gaze=target?{...target}:null;this.gazeAt=now;
  }
  look(now) {
    const t=ease((now-this.gazeAt)/240),target=this.gaze||{x:0,y:0};
    return {x:this.gazeFrom.x+(target.x-this.gazeFrom.x)*t,y:this.gazeFrom.y+(target.y-this.gazeFrom.y)*t,mix:this.gazeFrom.mix+((this.gaze?1:0)-this.gazeFrom.mix)*t};
  }
  playback(now) {
    const timeline=this.timelines[this.state];
    if(!timeline)return {expression:this.state,previous:this.state,stepIndex:0,stepCount:1,cycle:0,progress:1};
    const elapsed=Math.max(0,now-this.at);
    let cycle=Math.floor(elapsed/timeline.totalMs),local=elapsed%timeline.totalMs;
    let durations=null,block=0,count=timeline.steps.length;
    const seed=Math.floor(this.at)^Math.imul(STATES.indexOf(this.state)+1,65537);
    if(timeline.range) {
      count=timeline.steps.length*16;
      const [min,max]=timeline.range,blockMs=count*(min+max)/2;
      block=Math.floor(elapsed/blockMs);local=elapsed%blockMs;
      if(!timeline.cache||timeline.cache.block!==block||timeline.cache.seed!==seed)
        timeline.cache={block,seed,durations:randomIntervals(count,min,max,seed,block)};
      durations=timeline.cache.durations;
    }
    for(let index=0;index<count;index++) {
      const i=index%timeline.steps.length;
      const occurrence=durations?block*count+index:cycle*timeline.steps.length+index;
      const selected=selectStep(timeline,occurrence,seed),step=timeline.steps[selected];
      const duration=durations?durations[index]:step.transitionMs+step.holdMs;
      if(durations)cycle=block*16+Math.floor(index/timeline.steps.length);
      if(local<duration) {
        return {expression:step.expression,previous:timeline.steps[selectStep(timeline,occurrence-1,seed)].expression,
          referenceExpression:step.referenceExpression??null,stepIndex:i,stepCount:timeline.steps.length,cycle,durationMs:duration,remainingMs:duration-local,holdMs:duration-step.transitionMs,progress:clamp(local/step.transitionMs,0,1)};
      }
      local-=duration;
    }
    throw Error('Invalid playback position');
  }
  pose(now) {
    const d=this.definition,a=d.animations[this.state],playback=this.playback(now);
    const target=d.expressions[playback.expression];
    const e=(playback.stepIndex===0&&playback.cycle===0)?{...target}:
      blend(d.expressions[playback.previous],target,ease(playback.progress));
    const phase=(now-this.at)/a.periodMs*Math.PI*2;
    e.yaw+=Math.sin(phase)*a.yawAmplitude;
    e.pitch+=Math.sin(phase*0.73)*a.pitchAmplitude;
    e.mouthOpen+=a.mouthAmplitude*speechEnvelopeAt(now-this.at,a.periodMs,(Math.floor(this.at)^73));
    const entryMs=a.steps?a.steps[0].transitionMs:a.transitionMs;
    return this.origin?blend(this.origin,e,ease((now-this.at)/entryMs)):e;
  }
  sample(now) {
    if(!Number.isFinite(now))throw Error('Invalid sample time');
    const p=this.pose(now),look=this.look(now),d=this.definition,a=d.avatar;
    const ambient=1-look.mix;
    const yaw=p.yaw*ambient+look.x*24,pitch=p.pitch*ambient+look.y*18;
    const q=orientation(yaw,pitch,p.roll),blink=blinkAt(now);
    const active=this.playback(now);
    return {state:this.state,expression:active.expression,referenceExpression:active.referenceExpression??null,stepIndex:active.stepIndex,stepCount:active.stepCount,intervalMs:active.durationMs??null,remainingMs:active.remainingMs??null,pose:p,background:a.background,foreground:a.foreground,
      left:projectedPath(eyeOutline(-a.eyeSpacing/2*p.spacing,a.eyeY+p.leftY,a.eyeWidth*p.leftWidth,a.eyeHeight*p.leftOpen*blink,p.leftTilt),q,a),
      right:projectedPath(eyeOutline(a.eyeSpacing/2*p.spacing,a.eyeY+p.rightY,a.eyeWidth*p.rightWidth,a.eyeHeight*p.rightOpen*blink,p.rightTilt),q,a),
      mouth:projectedPath(mouthOutline(a,p),q,a)};
  }
}
