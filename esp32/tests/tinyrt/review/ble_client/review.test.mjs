// Read-only production-source review regressions. No BLE device access.
import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import {createRequire} from 'node:module';
const root=path.resolve(import.meta.dirname,'../../../../..');
const require=createRequire(path.join(root,'app/package.json'));
const ts=require('typescript');
function moduleFrom(relative,imports={},extra={}){
 const source=fs.readFileSync(path.join(root,relative),'utf8');
 const code=ts.transpileModule(source,{compilerOptions:{module:ts.ModuleKind.CommonJS,target:ts.ScriptTarget.ES2020}}).outputText;
 const module={exports:{}};
 vm.runInNewContext(code,{
  module,exports:module.exports,require:(name)=>{if(!(name in imports))throw new Error('unexpected import '+name);return imports[name];},
  Uint8Array,DataView,Error,Promise,Set,Map,Number,Math,String,parseInt,setTimeout,clearTimeout,console,...extra
 },{filename:relative});
 return module.exports;
}
const protocol=moduleFrom('app/src/protocol.ts');
const immediate=()=>new Promise(resolve=>setImmediate(resolve));
function appInfo(index=0){
 const raw=new Uint8Array(72);raw.set(Buffer.from(`demo.app${String(index).padStart(2,'0')}`));
 const v=new DataView(raw.buffer);v.setUint32(32,1,true);raw.fill(index+1,36,68);v.setUint32(68,300,true);
 return raw;
}
const legacyHello=new Uint8Array([1,0,0,0xa0,4,0,2,7]);

test('timed-out management must not write remaining fragments after close',async()=>{
 let releaseFirst,closed=false,afterClose=0,total=0;
 const radio={
  subscribe(){return ()=>{};},
  async close(){closed=true;},
  async write(){total++;if(closed)afterClose++;if(total===1)await new Promise(resolve=>{releaseFirst=resolve;});}
 };
 const link=new protocol.DeviceLink(radio,5);
 await assert.rejects(link.management(protocol.PREPARE,new Uint8Array(72)),/超时/);
 await link.close();releaseFirst();await immediate();await immediate();
 assert.equal(afterClose,0,`stale session issued ${afterClose} writes after close`);
});

function pageWith(connect,wanted=appInfo()){
 let page;
 moduleFrom('app/src/pages/index/index.ts',{
  '../../protocol.js':protocol,'../../wx-radio.js':{connect,scan:async()=>()=>{}},
  '../../example.js':{title:'Counter',packageBase64:'fixture',infoHex:Buffer.from(wanted).toString('hex')}
 },{wx:{},Page(value){page=value;}});
 page.data={...page.data};page.setData=function(fields){Object.assign(this.data,fields);};
 return page;
}
test('selecting a different empty badge must discard the old installed state',async()=>{
 const page=pageWith(async()=>({async management(op){return op===protocol.HELLO?legacyHello:new Uint8Array([0]);},async close(){}}));
 page.data={...page.data,selected:'badge-A',installed:true,progress:100};
 await page.select({currentTarget:{dataset:{id:'badge-B'}}});
 assert.equal(page.data.selected,'badge-B');
 assert.equal(page.data.installed,false,'badge-B has no apps but retains badge-A installed=true');
 assert.equal(page.data.progress,0);
});
test('uninstall requires NOT_FOUND and must reject a successful mismatched QUERY',async()=>{
 const page=pageWith(async()=>({
  async management(op){if(op===protocol.UNINSTALL)return new Uint8Array();return new Uint8Array(72);},
  async close(){}
 }));
 page.data={...page.data,selected:'badge-A',installed:true,progress:100};
 await page.uninstall();
 assert.notEqual(page.data.status,'已卸载','a malformed/different QUERY is not durable absence');
});

test('explicit close during a pending DATA write must stop later fragments',async()=>{
 let listener=()=>{},releaseData,closed=false,afterClose=0;
 const radio={
  subscribe(fn){listener=fn;return ()=>{};},async close(){closed=true;},
  async write(uuid,p){
   if(closed)afterClose++;
   if(uuid===protocol.CTRL&&p[0]===1){listener(protocol.CTRL,new Uint8Array([1,1,0,0,0,0,0,0]));return;}
   if(uuid===protocol.DATA&&!releaseData)await new Promise(resolve=>{releaseData=resolve;});
  }
 };
 const link=new protocol.DeviceLink(radio,100);
 const outcome=assert.rejects(link.transfer(new Uint8Array(100)));
 await immediate();await link.close();releaseData();await outcome;
 assert.equal(afterClose,0,'closed DATA sender must not continue on a reconnect');
});
test('failed device selection clears the old selected identity immediately',async()=>{
 const page=pageWith(async()=>{throw new Error('connection rejected');});
 page.data={...page.data,selected:'badge-A',installed:true,progress:100};
 await page.select({currentTarget:{dataset:{id:'badge-B'}}});
 assert.equal(page.data.selected,'');assert.equal(page.data.installed,false);assert.equal(page.data.progress,0);
});
test('a selected badge with exact installed info restores installed actions',async()=>{
 const list=new Uint8Array(73);list[0]=1;list.set(appInfo(),1);
 const page=pageWith(async()=>({async management(op){return op===protocol.HELLO?legacyHello:list;},async close(){}}));
 await page.select({currentTarget:{dataset:{id:'badge-B'}}});
 assert.equal(page.data.installed,true);assert.equal(page.data.progress,100);
});

test('selecting a badge with 16 apps recognizes an installed identity on the last page',async()=>{
 let pages=0;
 const page=pageWith(async()=>({
  async management(op,request){
   if(op===protocol.HELLO)return new Uint8Array([1,0,0,0,0x20,0,16,31]);
   assert.equal(op,24);assert.equal(request.length,10);assert.equal(request[0],0);
   const offset=request[1],count=Math.min(3,16-offset),raw=new Uint8Array(11+count*72);
   assert.deepEqual(request.subarray(2),new Uint8Array([offset?9:0,0,0,0,0,0,0,0]));
   raw[0]=9;raw.set([16,offset,count],8);
   for(let i=0;i<count;i++)raw.set(appInfo(offset+i),11+i*72);
   pages++;return raw;
  },async close(){}
 }),appInfo(15));
 await page.select({currentTarget:{dataset:{id:'badge-many'}}});
 assert.equal(page.data.selected,'badge-many');assert.equal(page.data.installed,true);
 assert.equal(page.data.progress,100);assert.equal(page.data.status,'已连接，设备有 16 个应用');assert.equal(pages,6);
});
test('only explicit NOT_FOUND confirms uninstall',async()=>{
 const page=pageWith(async()=>({
  async management(op){if(op===protocol.UNINSTALL)return new Uint8Array();throw new protocol.RemoteError(8);},
  async close(){}
 }));
 page.data={...page.data,selected:'badge-A',installed:true,progress:100};
 await page.uninstall();assert.equal(page.data.status,'已卸载');assert.equal(page.data.installed,false);
});
