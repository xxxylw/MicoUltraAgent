import {STATES} from './engine.mjs';

// A new connection resets ordering; it never renews the last lease by itself.
export class PresentationReceiver {
  constructor() { this.resetConnection(); this.deadline=-Infinity; this.current=null; }
  resetConnection() { this.epoch=null;this.sequence=0; }
  accept(text,now) {
    if(typeof text!=='string'||text.length>8192||!Number.isFinite(now))return null;
    let v;try{v=JSON.parse(text);}catch{return null;}
    if(!v||v.type!=='presentation.set'||v.version!==1||v.theme!=='mico-face-v1'||
      typeof v.runtime_epoch!=='string'||!/^[A-Za-z0-9-]{1,64}$/.test(v.runtime_epoch)||
      !Number.isSafeInteger(v.sequence)||v.sequence<=this.sequence||
      typeof v.turn_id!=='string'||v.turn_id.length>64||
      typeof v.reason!=='string'||v.reason.length>128||!STATES.includes(v.state)||
      !Number.isInteger(v.ttl_ms)||v.ttl_ms<1000||v.ttl_ms>10000||
      (this.epoch!==null&&this.epoch!==v.runtime_epoch))return null;
    if(v.gaze!==null&&(!v.gaze||['x','y'].some(k=>!Number.isFinite(v.gaze[k])||Math.abs(v.gaze[k])>1)))return null;
    this.epoch=v.runtime_epoch;this.sequence=v.sequence;this.deadline=now+v.ttl_ms;this.current=v;
    return v;
  }
  expired(now) { return now>=this.deadline; }
  ack() { return {type:'presentation.applied',version:1,runtime_epoch:this.epoch,sequence:this.sequence,theme:'mico-face-v1'}; }
}
