import test from 'node:test';
import assert from 'node:assert/strict';
import * as protocol from '../src/protocol.ts';
function identity(size=334){const r=new Uint8Array(72);r.set(new TextEncoder().encode('demo.game'));new DataView(r.buffer).setUint32(32,7,true);r.set(Array.from({length:32},(_,i)=>i),36);new DataView(r.buffer).setUint32(68,size,true);return r;}
function storage(){const r=new Uint8Array(92),v=protocol.view(r);v.setUint16(0,1,true);v.setUint16(2,1,true);r.set([0x10,0x32,0x54,0x76,0x98,0xba,0xdc,0xfe],4);
 [0x4e0000,0x4de000,300,4096,0x4dd000,0x4dd000,0x200000].forEach((n,i)=>v.setUint32(12+i*4,n,true));
 [16,1,0,0].forEach((n,i)=>v.setUint16(40+i*2,n,true));
 [65536,300000,200000,100000,8000000,6000000,5000000,2097152,123456,234567,5242880].forEach((n,i)=>v.setUint32(48+i*4,n,true));return r;}
// Hand-checked sizes include the section table, alignment and AOT metadata.
function details(kind='wasm'){
 const aot=kind!=='wasm',only=kind==='aot-only',r=new Uint8Array(248),v=new DataView(r.buffer);
 r.set([1,0,1,0,kind==='aot'||only?2:1,kind==='fallback'?1:0,only?2:aot?7:5,0]);
 r.set(identity(only?557:aot?638:334),8);r.set(new TextEncoder().encode('迷宫 🐍'),80);
 [42,1,15,16,100000,only?0:30,only?0:14,aot?29:0].forEach((n,i)=>v.setUint32(144+i*4,n,true));
 if(aot){v.setUint32(176,5,true);v.setUint32(180,7,true);r.set(new TextEncoder().encode('xtensa'),184);r.set(new TextEncoder().encode('esp32s3'),200);r.fill(9,216);}
 return r;
}
function runtime(backends=7){const r=new Uint8Array(136),v=new DataView(r.buffer);r.set([1,0,1,0,backends]);
 if(backends&2){v.setUint32(8,5,true);v.setUint32(12,1,true);r.set(new TextEncoder().encode('xtensa'),16);r.set(new TextEncoder().encode('esp32s3'),32);r.fill(1,48,80);r.fill(2,80,112);r.fill(3,112,132);v.setUint32(132,7,true);}return r;}
class Peer {raw=storage();info=details();profile=runtime();flags=127;calls:{op:number;payload:Uint8Array}[]=[];
 async management(op:number,payload=new Uint8Array()){this.calls.push({op,payload});if(op===16)return new Uint8Array([1,0,0,0,0x20,0,16,this.flags]);if(op===25)return this.raw;if(op===26)return this.info;if(op===27)return this.profile;throw Error('unexpected opcode');}}
test('storage reports precise generation, signed size and allocated space',async()=>{const p=new Peer(),s=await protocol.storageInfo(p);assert.equal(s.generation,'fedcba9876543210');assert.equal(s.package_bytes,300);assert.equal(s.allocated_bytes,4096);assert.equal(s.runtime_heap_peak,234567);assert.deepEqual(p.calls.map(c=>c.op),[16,25]);});
test('empty, full, fragmented and sixteen-app capacity are accepted',async()=>{
 for(const [count,used,allocated,largest,quarantined] of [[0,0,0,0x4de000,0],[5,0x4de000,0x4de000,0,1],[3,0x2de000,0x2de000,0x100000,1],[16,4800,65536,0x4ce000,2]]){
  const p=new Peer(),v=protocol.view(p.raw);[used,allocated,0x4de000-allocated,largest].forEach((n,i)=>v.setUint32(20+4*i,n,true));v.setUint16(42,count,true);v.setUint16(44,quarantined,true);
  const s=await protocol.storageInfo(p);assert.equal(s.installed_count,count);assert.equal(s.largest_free_bytes,largest);}
});
test('remote BUSY and quarantined identity failures do not retry',async()=>{
 class Reject extends Peer {async management(op:number,payload=new Uint8Array()){if(op===16)return super.management(op,payload);this.calls.push({op,payload});throw new protocol.RemoteError(op===25?6:9);}}
 const busy=new Reject();await assert.rejects(protocol.storageInfo(busy),protocol.RemoteError);assert.equal(busy.calls.length,2);
 const bad=new Reject();await assert.rejects(protocol.appInfo(bad,identity()),protocol.RemoteError);assert.equal(bad.calls.length,2);
});
test('storage rejects malformed size/schema/reserved/space and RAM counters',async()=>{
 for(const [off,size,n] of [[0,2,2],[2,2,2],[46,2,1],[12,4,8191],[16,4,0x4de001],[20,4,4097],[24,4,4095],[28,4,0],[32,4,0x4de000],[36,4,300],[40,2,17],[42,2,17],[44,2,2],[56,4,300001],[60,4,200001],[68,4,8000001],[72,4,6000001],[80,4,234568],[84,4,2097153],[20,4,0xffffffff],[24,4,0xffffffff],[28,4,0xffffffff]]){
  const p=new Peer();if(size===2)protocol.view(p.raw).setUint16(off,n,true);else protocol.view(p.raw).setUint32(off,n,true);await assert.rejects(protocol.storageInfo(p),undefined,`offset ${off}`);}
 for(const len of [0,91,93]){const p=new Peer();p.raw=new Uint8Array(len);await assert.rejects(protocol.storageInfo(p));}
});
test('RAM unavailable is explicit and queries require their advertised capability',async()=>{const p=new Peer();protocol.view(p.raw).setUint16(2,0,true);p.raw.fill(255,52,76);const s=await protocol.storageInfo(p);assert.equal(s.ram_valid,false);assert.equal(s.internal_ram_free_bytes,null);assert.equal(s.runtime_heap_used,123456);
 protocol.view(p.raw).setUint32(80,234568,true);await assert.rejects(protocol.storageInfo(p));
 const old=new Peer();old.flags=31;await assert.rejects(protocol.storageInfo(old));await assert.rejects(protocol.appInfo(old,identity()));await assert.rejects(protocol.runtimeInfo(old));assert.ok(old.calls.every(c=>c.op===16));
 const storageOnly=new Peer();storageOnly.flags=32;await protocol.storageInfo(storageOnly);await assert.rejects(protocol.appInfo(storageOnly,identity()));
 const sectionsOnly=new Peer();sectionsOnly.flags=64;await protocol.appInfo(sectionsOnly,identity());await protocol.runtimeInfo(sectionsOnly);await assert.rejects(protocol.storageInfo(sectionsOnly));});
test('app info matches identity, canonical title and section resource policy',async()=>{const p=new Peer(),s=await protocol.appInfo(p,identity());assert.equal(s.title,'迷宫 🐍');assert.equal(s.key_id,42);assert.equal(s.size,334);assert.equal(s.section_bits,5);assert.equal(s.package_format,1);
 assert.deepEqual(p.calls[1].payload,Uint8Array.from(Buffer.from('010064656d6f2e67616d65000000000000000000000000000000000000000000000007000000000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f','hex')));
 for(const [off,n] of [[40,8],[44,255],[76,335],[148,2],[152,16],[156,0],[156,17],[160,0],[160,100001],[164,8],[168,15],[164,0xffffffff],[168,0xffffffff]]){const bad=new Peer();protocol.view(bad.info).setUint32(off,n,true);await assert.rejects(protocol.appInfo(bad,identity()),undefined,`offset ${off}`);}
});
test('app info rejects invalid UTF8, padding, lengths and malformed requests',async()=>{
 for(const title of [[],Array(64).fill(65),[88,0,89],[0xc0,0xaf],[0xed,0xa0,0x80],[0xf4,0x90,0x80,0x80],[0xe4]]){const p=new Peer();p.info.fill(0,80,144);p.info.set(title,80);await assert.rejects(protocol.appInfo(p,identity()));}
 for(const length of [0,164,247,249]){const p=new Peer();p.info=new Uint8Array(length);await assert.rejects(protocol.appInfo(p,identity()));}
 for(const request of [new Uint8Array(),new Uint8Array(68),new Uint8Array(73)]){const p=new Peer();await assert.rejects(protocol.appInfo(p,request));assert.equal(p.calls.length,0);}
});
test('app info decodes AOT, WASM fallback and AOT-only sections',async()=>{
 for(const [kind,size,backend,reason,bits] of [['aot',638,2,0,7],['fallback',638,1,1,7],['aot-only',557,2,0,2]] as const){
  const p=new Peer();p.info=details(kind);const s=await protocol.appInfo(p,identity(size));
  assert.equal(s.size,size);assert.equal(s.selected_backend,backend);assert.equal(s.fallback_reason,reason);assert.equal(s.section_bits,bits);assert.equal(s.aot_size,29);assert.equal(s.target_arch,'xtensa');assert.equal(s.target_cpu,'esp32s3');assert.equal(s.compat_id,'09'.repeat(32));
  assert.equal((await protocol.appInfo(p,identity(size).slice(0,68))).size,size);
 }
});
test('app info rejects inconsistent backend, metadata and schema before use',async()=>{
 for(const [off,width,n] of [[0,2,2],[2,2,2],[4,1,0],[4,1,3],[5,1,1],[6,2,7],[176,4,5]]){
  const p=new Peer(),v=new DataView(p.info.buffer);if(width===1)p.info[off]=n;else if(width===2)v.setUint16(off,n,true);else v.setUint32(off,n,true);await assert.rejects(protocol.appInfo(p,identity()),undefined,`wasm offset ${off}`);
 }
 for(const [off,width,n] of [[4,1,1],[5,1,4],[6,2,3],[176,4,0],[180,4,3],[184,1,0],[191,1,65],[200,1,65]]){
  const p=new Peer();p.info=details('aot');if(width===1)p.info[off]=n;else if(width===2)new DataView(p.info.buffer).setUint16(off,n,true);else new DataView(p.info.buffer).setUint32(off,n,true);await assert.rejects(protocol.appInfo(p,identity(638)),undefined,`aot offset ${off}`);
 }
 const noCompat=new Peer();noCompat.info=details('aot');noCompat.info.fill(0,216);await assert.rejects(protocol.appInfo(noCompat,identity(638)));
 const wrongSize=new Peer();new DataView(wrongSize.info.buffer).setUint32(76,333,true);await assert.rejects(protocol.appInfo(wrongSize,identity().slice(0,68)),/分段大小/);
});
test('runtime info decodes disabled, production and development AOT profiles',async()=>{
 for(const backends of [1,3,7]){const p=new Peer();p.profile=runtime(backends);const s=await protocol.runtimeInfo(p);assert.equal(s.schema,1);assert.equal(s.package_formats,1);assert.equal(s.backends,backends);assert.equal(s.aot_enabled,backends!==1);assert.equal(s.development_aot,backends===7);assert.equal(s.target_cpu,backends===1?'':'esp32s3');assert.deepEqual(p.calls.map(c=>c.op),[16,27]);assert.equal(p.calls[1].payload.length,0);}
});
test('runtime info rejects unsupported schemas, backend flags and incomplete AOT profiles',async()=>{
 for(const [off,n] of [[0,2],[2,3],[4,0],[4,5],[4,15],[8,0],[12,0],[132,3]]){const p=new Peer(),v=new DataView(p.profile.buffer);if(off<4)v.setUint16(off,n,true);else v.setUint32(off,n,true);await assert.rejects(protocol.runtimeInfo(p),undefined,`offset ${off}`);}
 for(const [start,end] of [[16,32],[32,48],[48,80],[80,112],[112,132]]){const p=new Peer();p.profile.fill(0,start,end);await assert.rejects(protocol.runtimeInfo(p));}
 const disabled=new Peer();disabled.profile=runtime(1);disabled.profile[112]=1;await assert.rejects(protocol.runtimeInfo(disabled));
 for(const length of [0,135,137]){const p=new Peer();p.profile=new Uint8Array(length);await assert.rejects(protocol.runtimeInfo(p));}
});

test('app info cover bit includes section-table growth and alignment',async()=>{
 const p=new Peer();p.info=details('wasm');const v=protocol.view(p.info);v.setUint16(6,13,true);
 // Original Wasm30/resources14 layout334 grows table16, pad2, fixed cover133232.
 v.setUint32(76,133584,true);
 const value=await protocol.appInfo(p,p.info.subarray(8,80));assert.equal(value.cover_size,133232);assert.equal(value.section_bits,13);
});
