import test from 'node:test';
import assert from 'node:assert/strict';
import * as protocol from '../src/protocol.ts';

function record(index:number):Uint8Array {
 const raw=new Uint8Array(72);raw.set(new TextEncoder().encode(`demo.app${String(index).padStart(2,'0')}`));
 new DataView(raw.buffer).setUint32(32,1,true);raw.fill(index+1,36,68);new DataView(raw.buffer).setUint32(68,300,true);return raw;
}
class Peer {
 rows:Uint8Array[];flags=31;calls:{op:number;payload:Uint8Array}[]=[];conflicts=0;
 token=new Uint8Array([0x10,0x32,0x54,0x76,0x98,0xba,0xdc,0xfe]);
 corrupt:((raw:Uint8Array,offset:number)=>Uint8Array)|null=null;
 constructor(total=16){this.rows=Array.from({length:total},(_,i)=>record(i));}
 async management(op:number,payload=new Uint8Array()):Promise<Uint8Array>{
  this.calls.push({op,payload:payload.slice()});
  if(op===16){const raw=new Uint8Array([1,0,0,0,0x20,0,this.flags&16?16:2,this.flags]);return raw;}
  if(op===17||op===23){assert.equal(this.flags&16,0,'new host requires paging');const raw=new Uint8Array(1+this.rows.length*72);raw[0]=this.rows.length;this.rows.forEach((r,i)=>raw.set(r,1+i*72));return raw;}
  assert.equal(op,24);assert.equal(payload.length,10);assert.ok(payload[0]<=1);
  const offset=payload[1];assert.deepEqual(payload.subarray(2),offset?this.token:new Uint8Array(8));
  if(offset&&this.conflicts){this.conflicts--;this.token[0]++;throw new protocol.RemoteError(7);}
  const rows=this.rows.slice(offset,offset+3),raw=new Uint8Array(11+rows.length*72);
  raw.set(this.token);raw.set([this.rows.length,offset,rows.length],8);rows.forEach((r,i)=>raw.set(r,11+i*72));
  return this.corrupt?this.corrupt(raw,offset):raw;
 }
}
async function directory(peer:Peer,kind=0):Promise<Uint8Array[]> {
 return protocol.directoryRecords(peer,kind);
}
test('all 16 apps are read through six pages with exact 64-bit tokens',async()=>{
 const peer=new Peer();assert.deepEqual(await directory(peer),peer.rows);
 assert.deepEqual(peer.calls.filter(c=>c.op===24).map(c=>c.payload[1]),[0,3,6,9,12,15]);
 assert.deepEqual(peer.calls[1].payload,new Uint8Array(10));
});
test('quarantine pages and legacy hosts use the advertised protocol',async()=>{
 const peer=new Peer();assert.deepEqual(await directory(peer,1),peer.rows);
 assert.ok(peer.calls.filter(c=>c.op===24).every(c=>c.payload[0]===1));
 const old=new Peer(2);old.flags=15;assert.deepEqual(await directory(old),old.rows);
 assert.equal(old.calls.some(c=>c.op===24),false);
 const empty=new Peer(0);empty.token.fill(0);assert.deepEqual(await directory(empty),[]);
});
test('directory conflict retries from the beginning at most three times',async()=>{
 const peer=new Peer();peer.conflicts=1;assert.deepEqual(await directory(peer),peer.rows);
 assert.deepEqual(peer.calls.filter(c=>c.op===24).map(c=>c.payload[1]),[0,3,0,3,6,9,12,15]);
 const unstable=new Peer();unstable.conflicts=99;await assert.rejects(directory(unstable),protocol.RemoteError);
 assert.equal(unstable.calls.filter(c=>c.op===24).length,6);
});
test('malformed inventory cannot loop, truncate or combine different catalogs',async()=>{
 const cases:{[name:string]:(raw:Uint8Array,offset:number)=>Uint8Array}={
  truncated:r=>r.subarray(0,r.length-1),
  excessiveTotal:r=>{r[8]=17;return r;},
  wrongCursor:r=>{r[9]=1;return r;},
  noProgress:r=>{r[10]=0;return r.subarray(0,11);},
  generationChanged:(r,o)=>{if(o)r[0]++;return r;},
  totalChanged:(r,o)=>{if(o)r[8]=15;return r;},
  duplicateAcrossPages:(r,o)=>{if(o)r.set(record(2),11);return r;},
  unsorted:r=>{r.set(record(1),11);r.set(record(0),83);return r;},
  invalidId:r=>{r.fill(120,11,43);return r;},
  padding:r=>{r[42]=120;return r;},
  zeroVersion:r=>{r.fill(0,43,47);return r;},
  invalidSize:r=>{r.fill(255,79,83);return r;},
 };
 for(const [name,corrupt] of Object.entries(cases)){
  const peer=new Peer();peer.corrupt=corrupt;await assert.rejects(directory(peer),/目录/,name);
  assert.ok(peer.calls.filter(c=>c.op===24).length<=2,name);
 }
});
test('a larger package is rejected against the connected device maximum before transfer',async()=>{
 let calls=0,transfers=0;
 const peer={async management(op:number){calls++;assert.equal(op,16);return new Uint8Array([1,0,0,0xa0,4,0,2,7]);},async transfer(){transfers++;},async close(){}};
 await assert.rejects(protocol.install(async()=>peer,{bytes:new Uint8Array(2097152),info:new Uint8Array(72)}),/不支持/);
 assert.equal(transfers,0);assert.ok(calls<=3);
});
test('a package above two MiB is rejected before connecting even to a larger host',async()=>{
 let connections=0;
 await assert.rejects(protocol.install(async()=>{
  connections++;return {async management(){return new Uint8Array([1,0,0,0,0x40,0,16,31]);},async transfer(){},async close(){}};
 },{bytes:new Uint8Array(2097153),info:new Uint8Array(72)}),/大小/);
 assert.equal(connections,0);
});
