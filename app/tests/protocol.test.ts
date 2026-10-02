import test from 'node:test';
import assert from 'node:assert/strict';
import {frames,Decoder,RemoteError,install,HELLO,QUERY,PREPARE,DeviceLink,MGMT,CTRL,DATA} from '../src/protocol.ts';
const fromHex=(s:string)=>new Uint8Array(Buffer.from(s,'hex'));
test('MTU23 golden frame and full identity reconstruction',()=>{
 assert.deepEqual(frames(16,0x1234,new Uint8Array()),[fromHex('a7011000341200000000')]);
 const d=new Decoder(),payload=new Uint8Array(72).map((_,i)=>i),packets=frames(19,5,payload);
 let message:any;for(const p of packets){assert.ok(p.length<=20);message=d.feed(p);}
 assert.deepEqual(message,{op:19,id:5,response:false,payload});
 assert.throws(()=>d.feed(packets.at(-1)!));
});
const pkg={bytes:new Uint8Array(300),info:new Uint8Array(72)};
class Peer {
 mode:string;installed=false;transfers=0;connections=0;closed=0;
 constructor(mode:string){this.mode=mode;}
 async connect(){this.connections++;return this;}
 async close(){this.closed++;}
 async management(op:number,payload=new Uint8Array()):Promise<Uint8Array>{
  if(op===HELLO)return fromHex('010000a004000207');
  if(op===QUERY){if(!this.installed)throw new RemoteError(8);return pkg.info;}
  if(op===PREPARE){assert.equal(payload.length,72);return new Uint8Array();}
  throw new Error('unexpected operation');
 }
 async transfer(_bytes:Uint8Array){
  this.transfers++;
  if(this.mode==='lost'){this.installed=true;throw new Error('FINISH timeout');}
  if(this.mode==='disconnect'&&this.transfers===1)throw new Error('disconnected');
  if(this.mode==='reject')throw new RemoteError(9);
  this.installed=true;
 }
}
test('lost FINISH resolves by reconnect and exact persistent query',async()=>{
 const p=new Peer('lost');assert.equal(await install(()=>p.connect(),pkg),'installed');assert.equal(p.transfers,1);assert.equal(p.connections,2);assert.equal(p.closed,2);
});
test('uncommitted disconnect retries from beginning once',async()=>{
 const p=new Peer('disconnect');assert.equal(await install(()=>p.connect(),pkg),'installed');assert.equal(p.transfers,2);
});
test('signature rejection never retransmits or reports success',async()=>{
 const p=new Peer('reject');await assert.rejects(install(()=>p.connect(),pkg),RemoteError);assert.equal(p.transfers,1);
});
test('already installed does not transmit',async()=>{
 const p=new Peer('ok');p.installed=true;assert.equal(await install(()=>p.connect(),pkg),'already-installed');assert.equal(p.transfers,0);
});

test('management reply is correlated and fragmented at 20 bytes',async()=>{
 let listener:(uuid:string,p:Uint8Array)=>void=()=>{},writes=0;
 const rx=new Decoder();const radio={
  subscribe(f:typeof listener){listener=f;return ()=>{};},async close(){},
  async write(uuid:string,p:Uint8Array,response:boolean){
   assert.equal(uuid,MGMT);assert.equal(response,true);assert.ok(p.length<=20);writes++;
   const msg=rx.feed(p);if(msg){
    for(const frame of frames(msg.op,msg.id,new Uint8Array([0,0,42]),true))listener(MGMT,frame);
   }
  }
 };
 const link=new DeviceLink(radio,50);
 assert.deepEqual(await link.management(PREPARE,new Uint8Array(72)),new Uint8Array([42]));assert.equal(writes,8);await link.close();
});
test('missing management response times out',async()=>{
 const radio={subscribe(_f:any){return ()=>{};},async close(){},async write(){}};
 const link=new DeviceLink(radio,5);await assert.rejects(link.management(HELLO),/超时/);await link.close();
});

test('data goes to package target and CRC agrees with ISO-HDLC golden',async()=>{
 let listener:(uuid:string,p:Uint8Array)=>void=()=>{},payload:number[]=[],controls:number[]=[];
 const radio={subscribe(f:typeof listener){listener=f;return ()=>{};},async close(){},
  async write(uuid:string,p:Uint8Array,response:boolean){
   if(uuid===DATA){assert.equal(response,false);payload.push(...p);return;}
   assert.equal(uuid,CTRL);controls.push(p[0]);
   if(p[0]===1)assert.deepEqual(p,fromHex('010900000002'));
   if(p[0]===4)assert.deepEqual(p,fromHex('04090000002639f4cb'));
   listener(CTRL,fromHex(p[0]===1?'0101000000000000':p[0]===4?'0401000009000000':'0201000009000000'));
  }};
 const link=new DeviceLink(radio,30);await link.transfer(new TextEncoder().encode('123456789'));
 assert.deepEqual(controls,[1,4,2]);assert.equal(Buffer.from(payload).toString(),'123456789');await link.close();
});

test('QUERY not found leaves authenticated link usable for PREPARE',async()=>{
 let listener:(uuid:string,p:Uint8Array)=>void=()=>{};const rx=new Decoder();
 const radio={subscribe(f:typeof listener){listener=f;return ()=>{};},async close(){},async write(_uuid:string,p:Uint8Array){
  const m=rx.feed(p);if(m)for(const frame of frames(m.op,m.id,new Uint8Array([m.op===QUERY?8:0,0]),true))listener(MGMT,frame);
 }};
 const link=new DeviceLink(radio,30);await assert.rejects(link.management(QUERY,new Uint8Array(68)),RemoteError);
 assert.deepEqual(await link.management(PREPARE,new Uint8Array(72)),new Uint8Array());await link.close();
});
