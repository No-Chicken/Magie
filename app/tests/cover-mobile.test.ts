import test from 'node:test';
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import * as p from '../src/protocol.ts';
const id=new Uint8Array(68);id.set(new TextEncoder().encode('demo.cover'));p.view(id).setUint32(32,1,true);
function status(state:number,result=6,token=7){const raw=new Uint8Array(12),v=p.view(raw);v.setUint16(0,1,true);raw[2]=1;raw[3]=state;v.setUint32(4,token,true);v.setUint16(8,result,true);return raw;}
function receipt(){const raw=new Uint8Array(8),v=p.view(raw);v.setUint16(0,1,true);raw[2]=1;v.setUint32(4,7,true);return raw;}
test('portable SHA agrees with standard vectors and multi-block input',()=>{
 for(const data of [new Uint8Array(),new TextEncoder().encode('abc'),new Uint8Array(133232).fill(123)])assert.deepEqual(p.sha256(data),new Uint8Array(createHash('sha256').update(data).digest()));
});
test('confirmation waits for done and preserves legacy empty receipt',async()=>{
 let count=0;const link={async management(op:number){if(op===p.UNINSTALL)return receipt();return ++count===1?status(1):status(3,0);}};
 await p.confirmedOperation(link,p.UNINSTALL,id,{pollMs:0});assert.equal(count,2);
 await p.confirmedOperation({async management(){return new Uint8Array();}},p.UNINSTALL,id);
});
test('confirmation rejects cancelled, timed-out, failed and foreign token replies',async()=>{
 for(const raw of [status(4),status(5),status(3,5),status(3,0,8),status(1,0)])await assert.rejects(p.confirmedOperation({async management(op:number){return op===p.UNINSTALL?receipt():raw;}},p.UNINSTALL,id,{pollMs:0}));
});
function cover(){const r=new Uint8Array(133232),v=p.view(r);r.set(new TextEncoder().encode('TRCOV001'));v.setUint16(8,1,true);v.setUint16(10,1,true);v.setUint32(12,32,true);[210,210,150,150].forEach((n,i)=>v.setUint16(16+i*2,n,true));v.setUint32(24,88200,true);v.setUint32(28,45000,true);return r;}
test('cover assembly verifies digest, chunk bounds and dimensions',async()=>{
 const data=cover(),hash=new Uint8Array(createHash('sha256').update(data).digest());
 let corrupt=false;
 const link={async management(op:number,request?:Uint8Array){
  if(op===p.HELLO){const h=new Uint8Array(8);p.view(h).setUint16(0,1,true);p.view(h).setUint32(2,0x200000,true);h[6]=16;h[7]=128;return h;}
  const v=p.view(request!),offset=v.getUint32(68,true),count=Math.min(v.getUint16(72,true),data.length-offset),raw=new Uint8Array(48+count),out=p.view(raw);
  out.setUint16(0,1,true);out.setUint16(2,1,true);out.setUint32(4,data.length,true);out.setUint32(8,offset,true);out.setUint16(12,count,true);raw.set(hash,16);raw.set(data.subarray(offset,offset+count),48);if(corrupt)raw[16]^=1;return raw;
 }};
 const result=await p.appCover(link,id);assert.deepEqual(result.data,data);assert.equal(result.side_pixels.length,45000);
 corrupt=true;await assert.rejects(p.appCover(link,id));
});

test('fragmented free storage blocks PREPARE for the complete rounded new package',async()=>{
 let prepared=0,transfers=0;const bytes=new Uint8Array(4097),info=new Uint8Array(72);
 const storage=new Uint8Array(92),v=p.view(storage);v.setUint16(0,1,true);
 [24576,16384,600,8192,8192,4096,0x200000].forEach((n,i)=>v.setUint32(12+4*i,n,true));
 v.setUint16(40,16,true);v.setUint16(42,2,true);v.setUint32(76,0x200000,true);
 const link={async close(){},async transfer(){transfers++;},async management(op:number){
  if(op===p.HELLO){const raw=new Uint8Array(8);p.view(raw).setUint16(0,1,true);p.view(raw).setUint32(2,0x200000,true);raw[6]=16;raw[7]=103;return raw;}
  if(op===p.QUERY)throw new p.RemoteError(8);
  if(op===p.STORAGE)return storage;
  if(op===p.PREPARE){prepared++;return new Uint8Array();}throw new Error('unexpected op');
 }};
 await assert.rejects(p.install(async()=>link,{bytes,info}),e=>e instanceof p.RemoteError&&e.status===5);assert.equal(prepared,0);assert.equal(transfers,0);
});
