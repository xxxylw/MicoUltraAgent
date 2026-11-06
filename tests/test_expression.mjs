import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {FaceEngine,STATES,orientation,rotate,surfacePoint,project,blinkAt,validateDefinition,projectedPath} from '../display/renderer/engine.mjs';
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
console.log('Expression geometry, transitions, long uptime, gaze and protocol checks passed');
