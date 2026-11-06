import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {FaceEngine,STATES,orientation,rotate,surfacePoint,project,blinkAt,validateDefinition,projectedPath,speechEnvelopeAt} from '../display/renderer/engine.mjs';
import {PresentationReceiver} from '../display/renderer/protocol.mjs';
const definition=JSON.parse(readFileSync(new URL('../display/renderer/face.json',import.meta.url)));
const valid=(sequence=1,state='idle',epoch='test-epoch')=>JSON.stringify({type:'presentation.set',version:1,runtime_epoch:epoch,sequence,state,turn_id:'1',reason:'test',ttl_ms:4000,theme:'mico-face-v1',gaze:null});
const receiver=new PresentationReceiver();
assert(receiver.expired(0));assert(receiver.accept(valid(),100));assert(!receiver.expired(4099));
assert.equal(receiver.accept(valid(),2000),null);assert(receiver.expired(4100));
assert.equal(receiver.accept(valid(2,'idle','other-epoch'),4200),null);
assert.equal(receiver.accept(valid(2,'alien'),4200),null);assert.equal(receiver.accept('null',4200),null);
assert.equal(receiver.accept('{',4200),null);assert.equal(receiver.accept(valid(-1),4200),null);
assert(receiver.accept(valid(2,'speaking'),4300));assert.equal(receiver.ack().sequence,2);
receiver.resetConnection();assert(receiver.accept(valid(1,'working','new-epoch'),4400));
for(const patch of [{ttl_ms:1},{sequence:1.5},{gaze:{x:NaN,y:0}},{gaze:{x:2,y:0}},{theme:'other'},{version:2}]) {
  const value={...JSON.parse(valid(2)),...patch};assert.equal(receiver.accept(JSON.stringify(value),4500),null);
}
for(const from of STATES)for(const to of STATES) {
  const engine=new FaceEngine(definition,0);engine.setState(from,0);
  const before=engine.pose(111);engine.setState(to,111);const after=engine.pose(111);
  for(const k of Object.keys(before))assert(Math.abs(before[k]-after[k])<1e-10,`${from} -> ${to}: ${k}`);
  for(const time of [112,170,500,1000,900001,86400111]) {
    const sample=engine.sample(time);
    for(const k of ['left','right','mouth'])assert(sample[k]&&!/NaN|Infinity/.test(sample[k]));
    assert.deepEqual(engine.sample(time),sample,'Sampling changed the engine');
  }
  const at=engine.at;engine.setState(to,200);assert.equal(engine.at,at,'Repeated state restarted animation');
}
const engine=new FaceEngine(definition);
engine.setGaze({x:1,y:0.5},100);assert.equal(engine.look(100).mix,0);
assert.equal(engine.look(400).mix,1);const forward=engine.sample(400);
engine.setGaze(null,400);assert.deepEqual(engine.sample(400),forward,'Gaze release jumped');
assert.throws(()=>engine.setGaze({x:Infinity,y:0},0));
const q=orientation(90,0,0),v=rotate(q,[0,0,1]);assert(Math.abs(v[0]-1)<1e-9&&Math.abs(v[2])<1e-9);
assert.deepEqual(surfacePoint(0,0,[1,1,1]).point,[0,0,1]);
assert(project([0.5,0,1],4)[0]>project([0.5,0,0],4)[0],'Depth did not affect perspective');
const contour=[[-0.2,-0.2],[0.2,-0.2],[0.2,0.2],[-0.2,0.2]];
assert(projectedPath(contour,orientation(0,0,0),definition.avatar));
assert.equal(projectedPath(contour,orientation(180,0,0),definition.avatar),'','Back-facing contour remained visible');
assert.notEqual(projectedPath(contour,orientation(0,0,0),definition.avatar),projectedPath(contour,orientation(30,0,0),definition.avatar));
let longBlinks=0;for(let t=900000;t<930000;t+=10)if(blinkAt(t)<0.2)longBlinks++;
assert(longBlinks>0,'Blinking stopped after 15 minutes');
for(let t=0;t<86400000;t+=6000)assert.equal(blinkAt(t-0.01),blinkAt(t),'Blink time block jumped');
assert.throws(()=>validateDefinition({...definition,version:2}));
const malformed=structuredClone(definition);malformed.expressions.idle.yaw=Infinity;assert.throws(()=>validateDefinition(malformed));
// Fixed-duration definitions remain supported.
const fixedDefinition=structuredClone(definition);
for(const state of ['idle','listening','thinking','working']) {
  delete fixedDefinition.animations[state].intervalRangeMs;
  delete fixedDefinition.animations[state].selectionMode;
  delete fixedDefinition.animations[state].startExpressions;
}
// Every state owns its expression timeline; transitions and loop wrap remain continuous.
for(const state of ['idle','listening','thinking','working']) {
  const player=new FaceEngine(fixedDefinition,0);player.setState(state,0);
  const steps=definition.animations[state].steps;
  const total=steps.reduce((sum,s)=>sum+s.holdMs+s.transitionMs,0);
  let boundary=0;
  for(let cycle=0;cycle<3;cycle++) {
    boundary=cycle*total;
    for(let i=0;i<steps.length;i++) {
      const step=steps[i],held=boundary+step.transitionMs+1;
      assert.equal(player.playback(held).expression,step.expression);
      assert.equal(player.playback(held).stepIndex,i);
      assert.deepEqual(player.pose(held),definition.expressions[step.expression]);
      if(boundary>0) {
        const before=player.pose(boundary-0.01),after=player.pose(boundary+0.01);
        for(const key of Object.keys(before))assert(Math.abs(before[key]-after[key])<0.01,`${state}: jump at ${boundary}`);
      }
      const image=player.sample(held);
      for(const part of ['left','right','mouth'])assert(image[part]&&!/NaN|Infinity/.test(image[part]));
      boundary+=step.transitionMs+step.holdMs;
    }
  }
  player.setState(state,boundary-100);assert.equal(player.at,0,'Heartbeat reset the expression timeline');
  const previous=player.pose(boundary-50);player.setState('error',boundary-50);
  assert.deepEqual(player.pose(boundary-50),previous,'Error interrupted with a jump');
  assert.equal(player.sample(boundary+500).state,'error','Error waited for the sequence to finish');
}
// Random intervals vary on every occurrence, including later loops, with bounded caching.
for(const state of ['idle','listening','thinking','working']) {
  const player=new FaceEngine(definition,0);player.setState(state,0);
  const animation=definition.animations[state],steps=animation.steps,intervals=[],selected=[];
  const first=player.playback(0).expression,offset=steps.findIndex(s=>s.expression===first);
  if(state==='thinking')assert(['skeptical-left','skeptical-right'].includes(first));
  let time=0;
  for(let index=0;index<steps.length*35;index++) {
    const current=player.playback(time);
    assert.equal(current.stepIndex,index%steps.length);
    assert.equal(current.cycle,Math.floor(index/steps.length));
    if(animation.selectionMode==='shuffle') {
      assert(steps.some(s=>s.expression===current.expression));
      if(selected.length)assert.notEqual(current.expression,selected.at(-1),'Shuffle pool repeated adjacent expressions');
    } else assert.equal(current.expression,steps[(offset+index)%steps.length].expression);
    selected.push(current.expression);
    assert(current.durationMs>=3000&&current.durationMs<=10000);
    assert.equal(current.holdMs+500,current.durationMs);
    intervals.push(current.durationMs);
    const held=time+501;
    assert.deepEqual(player.pose(held),definition.expressions[current.expression]);
    const before=player.pose(time+current.durationMs-0.01),after=player.pose(time+current.durationMs+0.01);
    for(const key of Object.keys(before))assert(Math.abs(before[key]-after[key])<0.01,'Random boundary jumped');
    time+=current.durationMs;
  }
  if(animation.selectionMode==='shuffle')for(let at=0;at<selected.length;at+=steps.length)assert.equal(new Set(selected.slice(at,at+steps.length)).size,steps.length,'Shuffle pool omitted a candidate');
  assert(new Set(intervals).size>steps.length*10,'Expression timing repeats too much');
  assert(Math.min(...intervals)<4000&&Math.max(...intervals)>9000,'Random range is not used');
  const later=player.sample(86400111),past=player.sample(100);
  assert.deepEqual(player.sample(86400111),later,'Random timing depends on sampling history');
  assert.deepEqual(player.sample(100),past);
  assert(player.timelines[state].cache.durations.length<=512,'Random schedule cache grew without bounds');
  const at=player.at;player.setState(state,10000);assert.equal(player.at,at);
  const pose=player.pose(2000);player.setState('error',2000);assert.deepEqual(player.pose(2000),pose);
}
const thinkingStarts=new Set(),idleStarts=new Set();
for(let time=0;time<100;time++) {
  const player=new FaceEngine(definition,time);
  idleStarts.add(player.playback(time).expression);
  player.setState('thinking',time+1000);
  const first=player.playback(time+1000).expression;
  assert(['skeptical-left','skeptical-right'].includes(first));thinkingStarts.add(first);
}
assert.equal(thinkingStarts.size,2,'Thinking always starts from the same side');
assert.equal(idleStarts.size,definition.animations.idle.steps.length,'Idle initial sampling does not cover its pool');
const idlePool=new Set(definition.animations.idle.steps.map(s=>s.expression));
const workingPool=new Set(definition.animations.working.steps.map(s=>s.expression));
assert.equal(idlePool.size,6);assert.equal(workingPool.size,5);
assert.deepEqual([...workingPool].filter(key=>idlePool.has(key)).sort(),['attentive-left','glance-down']);
const reusable=Object.keys(definition.expressions).filter(key=>!STATES.includes(key));
assert.deepEqual([...new Set([...idlePool,...workingPool])].sort(),reusable.sort(),'Some reusable expressions were not assigned');
const badStart=structuredClone(definition);badStart.animations.thinking.startExpressions=['missing'];
assert.throws(()=>validateDefinition(badStart));
const badSelection=structuredClone(definition);badSelection.animations.idle.selectionMode='unknown';
assert.throws(()=>validateDefinition(badSelection));
const badRange=structuredClone(definition);badRange.animations.idle.intervalRangeMs=[10000,3000];
assert.throws(()=>validateDefinition(badRange));
const shortRange=structuredClone(definition);shortRange.animations.idle.intervalRangeMs=[100,400];
assert.throws(()=>validateDefinition(shortRange));
const missingStep=structuredClone(definition);missingStep.animations.idle.steps[0].expression='missing';
assert.throws(()=>validateDefinition(missingStep));
const badStepTime=structuredClone(definition);badStepTime.animations.thinking.steps[0].holdMs=NaN;
assert.throws(()=>validateDefinition(badStepTime));
const emptySteps=structuredClone(definition);emptySteps.animations.listening.steps=[];
assert.throws(()=>validateDefinition(emptySteps));
const peaks=[];
let pauses=0;
for(let beat=0;beat<40;beat++) {
  let peak=0;
  for(let step=0;step<=100;step++) {
    const time=(beat+step/100)*430,value=speechEnvelopeAt(time,430);
    assert(value>=0&&value<=1&&Number.isFinite(value),'Speech opening exceeded its bounds');
    assert.equal(speechEnvelopeAt(time,430),value,'Speech motion depends on sampling history');
    assert(Math.abs(value-speechEnvelopeAt(time+1,430))<0.03,'Speech pulse jumped');
    peak=Math.max(peak,value);
  }
  if(peak===0)pauses++;else peaks.push(peak);
}
assert(pauses>0&&pauses<20,'Speech has no short pauses or too many');
assert(Math.max(...peaks)-Math.min(...peaks)>0.4,'Speech opening amplitude is too regular');
assert.notEqual(speechEnvelopeAt(170,430,13),speechEnvelopeAt(170,430,14),'Speech seeds do not vary');
console.log('Expression geometry, transitions, long uptime, gaze and protocol checks passed');
