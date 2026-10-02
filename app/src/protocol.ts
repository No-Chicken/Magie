export const HELLO=16, LIST=17, QUERY=18, PREPARE=19, UNINSTALL=20, LAUNCH=21, STOP=22;
export const LIST_QUARANTINED=23, LIST_PAGE=24, CAP_QUARANTINE=8, CAP_PAGED_LIST=16;
export const STORAGE=25, APP_INFO=26, RUNTIME_INFO=27, CAP_STORAGE=32, CAP_PACKAGE_SECTIONS=64;
export const APP_COVER=28, MOBILE_STATUS=29, CAP_COVER_MOBILE_CONFIRM=128;
const MAX_APPS=16, MAX_PACKAGE_SIZE=0x200000;
export const SVC='5377e411-0c9d-42a7-194b-5e8c71d23a6f';
export const CTRL=SVC.replace('e411-','e412-'), DATA=SVC.replace('e411-','e413-'), MGMT=SVC.replace('e411-','e414-');
export class RemoteError extends Error { status:number; constructor(status:number){super(`设备拒绝操作 (${status})`);this.status=status;} }
export const equal=(a:Uint8Array,b:Uint8Array)=>a.length===b.length&&a.every((v,i)=>v===b[i]);
export const view=(a:Uint8Array)=>new DataView(a.buffer,a.byteOffset,a.byteLength);
export function frames(op:number,id:number,payload:Uint8Array,response=false):Uint8Array[]{
 if(!Number.isInteger(id)||id<1||id>65535||payload.length>256)throw new Error('消息超限');
 const result:Uint8Array[]=[];
 for(let off=0;off<Math.max(1,payload.length);off+=10){
  const count=Math.min(10,payload.length-off),p=new Uint8Array(10+count),v=view(p);
  p.set([0xa7,1,op,response?1:0]);v.setUint16(4,id,true);v.setUint16(6,payload.length,true);v.setUint16(8,off,true);p.set(payload.subarray(off,off+count),10);result.push(p);
 }
 return result;
}
export interface Message {op:number;id:number;response:boolean;payload:Uint8Array;}
export class Decoder {
 private state:{op:number;id:number;response:boolean;total:number}|null=null;
 private data:number[]=[];
 reset(){this.state=null;this.data=[];}
 feed(p:Uint8Array):Message|null {
  try {
   if(p.length<10||p.length>20||p[0]!==0xa7||p[1]!==1||p[3]>1)throw new Error('错误消息头');
   const v=view(p),id=v.getUint16(4,true),total=v.getUint16(6,true),off=v.getUint16(8,true),size=p.length-10;
   if(!id||total>256||off>total||size>total-off||(total>0&&size===0))throw new Error('错误消息长度');
   if(!this.state){if(off)throw new Error('缺少首片');this.state={op:p[2],id,response:!!p[3],total};}
   const s=this.state;
   if(s.id!==id||s.op!==p[2]||s.response!==!!p[3]||s.total!==total||off!==this.data.length)throw new Error('消息乱序');
   this.data.push(...p.subarray(10));
   if(this.data.length!==total)return null;
   const message={op:s.op,id:s.id,response:s.response,payload:new Uint8Array(this.data)};this.reset();return message;
  }catch(e){this.reset();throw e;}
 }
}
export interface PackageData {bytes:Uint8Array;info:Uint8Array;}
export interface InstallLink {
 management(op:number,payload?:Uint8Array):Promise<Uint8Array>;
 transfer(bytes:Uint8Array,progress?:(done:number,total:number)=>void):Promise<void>;
 close():Promise<void>;
}
export async function directoryRecords(link:Pick<InstallLink,'management'>,kind=0):Promise<Uint8Array[]> {
 if(kind!==0&&kind!==1)throw new Error('错误目录类型');
 const hello=await link.management(HELLO);
 if(hello.length!==8)throw new Error('设备 HELLO 回复异常');
 const maximum=view(hello).getUint32(2,true),maxApps=hello[6],flags=hello[7];
 if(view(hello).getUint16(0,true)!==1||maximum<256||maxApps<1||maxApps>MAX_APPS)throw new Error('设备 HELLO 容量异常');
 if(kind===1&&!(flags&CAP_QUARANTINE))throw new Error('设备不支持隔离目录');
 let previous='';
 const append=(records:Uint8Array[],payload:Uint8Array)=>{
  for(let off=0;off<payload.length;off+=72){
   const raw=payload.slice(off,off+72),end=raw.subarray(0,32).indexOf(0);
   if(raw.length!==72||end<1||end>31)throw new Error('目录记录身份异常');
   const name=String.fromCharCode(...raw.subarray(0,end));
   const size=view(raw).getUint32(68,true);
   if(!/^[a-z0-9._-]{1,31}$/.test(name)||raw.subarray(end,32).some(v=>v!==0)
      ||view(raw).getUint32(32,true)===0||size<256||size>Math.min(maximum,MAX_PACKAGE_SIZE))throw new Error('目录记录身份或大小异常');
   if(name<=previous)throw new Error('目录记录重复或顺序异常');
   records.push(raw);previous=name;
  }
 };
 if(!(flags&CAP_PAGED_LIST)){
  const raw=await link.management(kind?LIST_QUARANTINED:LIST),records:Uint8Array[]=[];
  if(!raw.length||raw[0]>Math.min(2,maxApps)||raw.length!==1+raw[0]*72)throw new Error('设备目录回复异常');
  append(records,raw.subarray(1));return records;
 }
 for(let attempt=0;attempt<3;attempt++){
  const records:Uint8Array[]=[];let token=new Uint8Array(8),total:number|undefined;previous='';
  try{
   // Keep the u64 token as bytes: ES2019 clients must not round large generations.
   for(let page=0;page<MAX_APPS;page++){
    const offset=records.length,request=new Uint8Array(10);request.set([kind,offset]);request.set(token,2);
    const raw=await link.management(LIST_PAGE,request);
    if(raw.length<11)throw new Error('目录分页回复过短');
    const advertised=raw[8],cursor=raw[9],count=raw[10];
    if(advertised>maxApps||cursor!==offset||count>3||offset+count>advertised||raw.length!==11+count*72
       ||(count===0&&offset!==advertised))throw new Error('目录分页边界异常');
    if(total!==undefined&&(advertised!==total||!equal(token,raw.subarray(0,8))))throw new Error('目录分页版本异常');
    token=raw.slice(0,8);total=advertised;append(records,raw.subarray(11));
    if(records.length===total)return records;
   }
  }catch(error){
   if(!(error instanceof RemoteError)||error.status!==7||attempt===2)throw error;
   continue;
  }
  throw new Error('目录分页未结束');
 }
 throw new Error('目录持续变化，请重试');
}
async function queryHello(link:Pick<InstallLink,'management'>,capability=CAP_STORAGE):Promise<{maximum:number;maxApps:number;flags:number}>{
 const raw=await link.management(HELLO);
 if(raw.length!==8)throw new Error('设备 HELLO 回复异常');
 const v=view(raw),maximum=v.getUint32(2,true),maxApps=raw[6];
 if(v.getUint16(0,true)!==1||maximum<256||maximum>MAX_PACKAGE_SIZE||maxApps<1||maxApps>MAX_APPS||!(raw[7]&capability))throw new Error('设备不支持此查询');
 return {maximum,maxApps,flags:raw[7]};
}
export interface StorageInfo {
 schema:number;flags:number;generation:string;ram_valid:boolean;
 package_total_bytes:number;data_bytes:number;package_bytes:number;allocated_bytes:number;
 free_bytes:number;largest_free_bytes:number;max_package_size:number;max_apps:number;
 installed_count:number;quarantined_count:number;app_data_total_bytes:number;shared_assets_total_bytes:number;
 internal_ram_total_bytes:number|null;internal_ram_free_bytes:number|null;internal_ram_largest_free_bytes:number|null;
 external_ram_total_bytes:number|null;external_ram_free_bytes:number|null;external_ram_largest_free_bytes:number|null;
 runtime_heap_limit:number;runtime_heap_used:number;runtime_heap_peak:number;
}
const hex=(raw:Uint8Array)=>Array.from(raw,n=>n.toString(16).padStart(2,'0')).join('');
/** Schema 1; generation is an exact 16-digit hexadecimal opaque token. */
export async function storageInfo(link:Pick<InstallLink,'management'>):Promise<StorageInfo>{
 const {maximum,maxApps}=await queryHello(link),raw=await link.management(STORAGE);
 if(raw.length!==92)throw new Error('空间回复长度异常');
 const v=view(raw),u=(o:number)=>v.getUint32(o,true),schema=v.getUint16(0,true),flags=v.getUint16(2,true);
 if(schema!==1||(flags&~1)||v.getUint16(46,true)!==0)throw new Error('空间版本、标记或保留位异常');
 const total=u(12),data=u(16),used=u(20),allocated=u(24),free=u(28),largest=u(32),limit=u(36);
 const count=v.getUint16(42,true),quarantined=v.getUint16(44,true);
 if(total<8192||total%4096||data!==total-8192||allocated>data||allocated%4096||free!==data-allocated
    ||largest>free||largest%4096||(free>0&&largest===0)||largest*(count+1)<free
    ||limit!==maximum||v.getUint16(40,true)!==maxApps||count>maxApps||quarantined>count
    ||used<count*256||used>count*limit||used>allocated||allocated-used>count*4095||allocated<count*4096
    ||u(48)%4096||u(88)%4096)throw new Error('空间容量或数量不一致');
 if(flags&1){
  for(const o of [52,64])if(u(o+8)>u(o+4)||u(o+4)>u(o))throw new Error('RAM 计数不一致');
 }
 if(u(80)>u(84)||u(84)>u(76))throw new Error('运行时内存计数不一致');
 const ram=(o:number):number|null=>flags&1?u(o):null;
 return {schema,flags,generation:hex(raw.slice(4,12).reverse()),ram_valid:!!(flags&1),
  package_total_bytes:total,data_bytes:data,package_bytes:used,allocated_bytes:allocated,free_bytes:free,
  largest_free_bytes:largest,max_package_size:limit,max_apps:maxApps,installed_count:count,quarantined_count:quarantined,
  app_data_total_bytes:u(48),internal_ram_total_bytes:ram(52),internal_ram_free_bytes:ram(56),internal_ram_largest_free_bytes:ram(60),
  external_ram_total_bytes:ram(64),external_ram_free_bytes:ram(68),external_ram_largest_free_bytes:ram(72),
  runtime_heap_limit:u(76),runtime_heap_used:u(80),runtime_heap_peak:u(84),shared_assets_total_bytes:u(88)};
}
function checkedInfo(raw:Uint8Array,maximum=MAX_PACKAGE_SIZE):string {
 if(raw.length!==72)throw new Error('应用身份长度异常');
 const end=raw.subarray(0,32).indexOf(0),name=String.fromCharCode(...raw.subarray(0,Math.max(0,end))),v=view(raw);
 if(end<1||end>31||!/^[a-z0-9._-]{1,31}$/.test(name)||raw.subarray(end,32).some(n=>n!==0)
    ||v.getUint32(32,true)===0||v.getUint32(68,true)<256||v.getUint32(68,true)>Math.min(maximum,MAX_PACKAGE_SIZE))throw new Error('应用身份或大小异常');
 return name;
}
function checkedTitle(raw:Uint8Array):string {
 const end=raw.indexOf(0);if(end<1||raw.subarray(end).some(n=>n!==0))throw new Error('应用标题编码异常');
 let text='';
 for(let i=0;i<end;){let cp=raw[i++],count=0,minimum=0;
  if(cp<0x80){}else if(cp>=0xc2&&cp<=0xdf){cp&=31;count=1;minimum=0x80;}
  else if(cp>=0xe0&&cp<=0xef){cp&=15;count=2;minimum=0x800;}
  else if(cp>=0xf0&&cp<=0xf4){cp&=7;count=3;minimum=0x10000;}
  else throw new Error('应用标题 UTF-8 异常');
  if(count>end-i)throw new Error('应用标题 UTF-8 截断');
  while(count--){const n=raw[i++];if((n&0xc0)!==0x80)throw new Error('应用标题 UTF-8 异常');cp=(cp<<6)|(n&63);}
  if(cp<minimum||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff))throw new Error('应用标题 UTF-8 异常');
  text+=String.fromCodePoint(cp);
 }
 return text;
}
export interface AppInfo {
 app_id:string;version:number;sha256:string;size:number;title:string;key_id:number;abi_version:number;
 permissions:number;memory_pages:number;instruction_budget:number;wasm_size:number;assets_size:number;
 schema:number;package_format:number;selected_backend:number;fallback_reason:number;section_bits:number;
 aot_size:number;cover_size:number;aot_format:number;safety_flags:number;target_arch:string;target_cpu:string;compat_id:string;
}
/** Only fully verified healthy metadata matching the requested identity68/info72. */
export async function appInfo(link:Pick<InstallLink,'management'>,identity:Uint8Array):Promise<AppInfo>{
 const expected=identity.slice();if(expected.length!==68&&expected.length!==72)throw new Error('应用身份长度异常');
 const check=new Uint8Array(72);check.set(expected);if(expected.length===68)view(check).setUint32(68,256,true);checkedInfo(check);
 const {maximum}=await queryHello(link,CAP_PACKAGE_SECTIONS),request=new Uint8Array(70);request[0]=1;request.set(expected.subarray(0,68),2);
 const raw=await link.management(APP_INFO,request);
 if(raw.length!==248)throw new Error('应用详情长度异常');
 const app_id=checkedInfo(raw.subarray(8,80),maximum),v=view(raw),u=(o:number)=>v.getUint32(o,true);
 if(!equal(raw.subarray(8,8+expected.length),expected))throw new Error('应用详情身份或大小不匹配');
 const schema=v.getUint16(0,true),package_format=v.getUint16(2,true),selected_backend=raw[4],fallback_reason=raw[5],section_bits=v.getUint16(6,true);
 const title=checkedTitle(raw.subarray(80,144)),size=u(76),key_id=u(144),abi_version=u(148),permissions=u(152),memory_pages=u(156),instruction_budget=u(160),wasm_size=u(164),assets_size=u(168),aot_size=u(172),aot_format=u(176),safety_flags=u(180);
 const sections=(wasm_size?1:0)|(aot_size?2:0)|(assets_size?4:0);
 if(schema!==1||package_format!==1||![1,2].includes(selected_backend)||fallback_reason>3||(section_bits&7)!==sections||(section_bits&~15)||!sections||!(wasm_size||aot_size)||abi_version!==1||(permissions&~15)||memory_pages<1||memory_pages>16||instruction_budget<1||instruction_budget>100000||(wasm_size!==0&&wasm_size<=8))throw new Error('应用详情资源策略异常');
 let target_arch='',target_cpu='';
 if(aot_size){target_arch=checkedTarget(raw.subarray(184,200));target_cpu=checkedTarget(raw.subarray(200,216));if(!aot_format||safety_flags!==7||!raw.subarray(216,248).some(Boolean))throw new Error('AOT 元数据异常');}
 else if(raw.subarray(176).some(Boolean))throw new Error('多余 AOT 元数据');
 if(selected_backend===2?(!aot_size||fallback_reason!==0):(!wasm_size||!!aot_size!==!!fallback_reason))throw new Error('应用执行后端异常');
 let calculated=256+16*((wasm_size?1:0)+(aot_size?1:0)+(assets_size?1:0)+(section_bits&8?1:0));
 for(const length of [wasm_size,aot_size?256+aot_size:0,assets_size,section_bits&8?133232:0])if(length)calculated=Math.ceil(calculated/4)*4+length;
 if(calculated!==size)throw new Error('应用分段大小异常');
 return {app_id,version:u(40),sha256:hex(raw.subarray(44,76)),size,title,key_id,abi_version,permissions,memory_pages,instruction_budget,wasm_size,assets_size,schema,package_format,selected_backend,fallback_reason,section_bits,aot_size,cover_size:section_bits&8?133232:0,aot_format,safety_flags,target_arch,target_cpu,compat_id:hex(raw.subarray(216,248))};
}
function checkedTarget(raw:Uint8Array):string{
 const end=raw.indexOf(0);if(end<1||raw.subarray(end).some(Boolean))throw new Error('目标标识异常');
 const value=String.fromCharCode(...raw.subarray(0,end));if(!/^[a-z0-9_-]{1,15}$/.test(value))throw new Error('目标标识异常');return value;
}
export async function runtimeInfo(link:Pick<InstallLink,'management'>){
 const {maximum,maxApps,flags}=await queryHello(link,CAP_PACKAGE_SECTIONS),raw=await link.management(RUNTIME_INFO);
 if(raw.length!==136)throw new Error('运行时详情长度异常');
 const v=view(raw),u=(o:number)=>v.getUint32(o,true),schema=v.getUint16(0,true),package_formats=v.getUint16(2,true),backends=u(4);
 if(schema!==1||package_formats!==1||(backends&~7)||!(backends&1)||((backends&4)&&!(backends&2)))throw new Error('运行时配置异常');
 let target_arch='',target_cpu='';
 if(backends&2){target_arch=checkedTarget(raw.subarray(16,32));target_cpu=checkedTarget(raw.subarray(32,48));if(!u(8)||!u(12)||u(132)!==7||![raw.subarray(48,80),raw.subarray(80,112),raw.subarray(112,132)].every(a=>a.some(Boolean)))throw new Error('AOT 配置不完整');}
 else if(raw.subarray(8).some(Boolean))throw new Error('未启用 AOT 的字段异常');
 return {schema,package_formats,backends,capabilities:flags,max_package_size:maximum,max_apps:maxApps,aot_enabled:!!(backends&2),development_aot:!!(backends&4),aot_format:u(8),runtime_abi_revision:u(12),target_arch,target_cpu,compat_id:hex(raw.subarray(48,80)),options_sha256:hex(raw.subarray(80,112)),wamr_commit:hex(raw.subarray(112,132)),required_safety_flags:u(132)};
}
async function installed(link:InstallLink,info:Uint8Array):Promise<boolean>{
 try{const reply=await link.management(QUERY,info.subarray(0,68));if(!equal(reply,info))throw new Error('设备返回了不同应用版本');return true;}
 catch(e){if(e instanceof RemoteError&&e.status===8)return false;throw e;}
}
export async function install(connect:()=>Promise<InstallLink>,pkg:PackageData,progress?:(done:number,total:number)=>void):Promise<string>{
 if(pkg.info.length!==72)throw new Error('错误应用身份');
 if(pkg.bytes.length<256||pkg.bytes.length>MAX_PACKAGE_SIZE)throw new Error('应用包大小超限');
 let transfers=0,lastError:unknown;
 for(let attempt=0;attempt<3;attempt++){
  let link:InstallLink|undefined;
  try{
   link=await connect();const hello=await link.management(HELLO);
   if(hello.length!==8||view(hello).getUint16(0,true)!==1||view(hello).getUint32(2,true)<pkg.bytes.length||hello[6]<1||!(hello[7]&1))throw new Error('设备不支持此应用');
   if(await installed(link,pkg.info))return transfers?'installed':'already-installed';
   if(lastError instanceof RemoteError||transfers>=2)throw lastError;
   if(hello[7]&CAP_STORAGE){const capacity=await storageInfo(link),required=Math.ceil(pkg.bytes.length/4096)*4096;if(required>capacity.free_bytes||required>capacity.largest_free_bytes)throw new RemoteError(5);}
   await confirmedOperation(link,PREPARE,pkg.info);transfers++;
   await link.transfer(pkg.bytes,progress);
   if(await installed(link,pkg.info))return 'installed';
   throw new Error('传输完成，尚未确认安装');
  }catch(e){lastError=e;}
  finally{if(link)await link.close();}
 }
 throw lastError??new Error('安装失败');
}
export interface Radio {
 write(uuid:string,data:Uint8Array,response:boolean):Promise<void>;
 subscribe(listener:(uuid:string,data:Uint8Array)=>void):()=>void;
 close():Promise<void>;
}
function limit<T>(promise:Promise<T>,ms:number):Promise<T>{
 return new Promise((resolve,reject)=>{
  const timer=setTimeout(()=>reject(new Error('连接超时，请重新连接')),ms);
  promise.then(value=>{clearTimeout(timer);resolve(value);},error=>{clearTimeout(timer);reject(error);});
 });
}
function crc32(bytes:Uint8Array):number{
 let crc=0xffffffff;
 for(const byte of bytes){crc^=byte;for(let i=0;i<8;i++)crc=(crc>>>1)^((crc&1)?0xedb88320:0);}
 return (crc^0xffffffff)>>>0;
}
type Pending={op:number;id?:number;resolve:(p:Uint8Array)=>void;reject:(e:unknown)=>void;};
export class DeviceLink implements InstallLink {
 private radio:Radio;private timeout:number;private unsubscribe:()=>void;
 private decoder=new Decoder();private nextId=1;private pending:Pending|null=null;private ack:Pending|null=null;private closed=false;private generation=0;
 constructor(radio:Radio,timeout=30000){
  this.radio=radio;this.timeout=timeout;this.unsubscribe=radio.subscribe((uuid,p)=>this.receive(uuid.toLowerCase(),p));
 }
 private assertCurrent(generation:number){
  if(this.closed||this.generation!==generation)throw new Error('连接或操作已结束');
 }
 private receive(uuid:string,p:Uint8Array){
  if(uuid===CTRL&&p.length===8&&this.ack){
   if(p[0]===3&&this.ack.op!==3)this.ack.reject(new Error('设备取消了安装'));
   else if(p[0]===this.ack.op)this.ack.resolve(p);
  }
  if(uuid!==MGMT||!this.pending)return;
  try{
   const m=this.decoder.feed(p);if(!m||!m.response||m.op!==this.pending.op||m.id!==this.pending.id)return;
   if(m.payload.length<2)throw new Error('错误回复');
   const status=view(m.payload).getUint16(0,true);
   if(status)this.pending.reject(new RemoteError(status));else this.pending.resolve(m.payload.subarray(2));
  }catch(e){this.pending.reject(e);}
 }
 async management(op:number,payload=new Uint8Array()):Promise<Uint8Array>{
  if(this.closed||this.pending||this.ack)throw new Error('连接不可用或正在操作');
  const id=this.nextId,generation=++this.generation;this.nextId=this.nextId%65535+1;
  const answer=new Promise<Uint8Array>((resolve,reject)=>{this.pending={op,id,resolve,reject};});
  const send=async()=>{for(const p of frames(op,id,payload)){
   this.assertCurrent(generation);
   await this.radio.write(MGMT,p,true);
   this.assertCurrent(generation);
  }};
  try{return (await limit(Promise.all([send(),answer]),this.timeout))[1];}
  catch(e){if(!(e instanceof RemoteError))this.closed=true;throw e;}
  finally{if(this.generation===generation)this.generation++;this.pending=null;this.decoder.reset();}
 }
 private async control(op:number,body=new Uint8Array()):Promise<Uint8Array>{
  if(this.closed||this.pending||this.ack)throw new Error('连接不可用或正在操作');
  const p=new Uint8Array(1+body.length);p[0]=op;p.set(body,1);
  const answer=new Promise<Uint8Array>((resolve,reject)=>{this.ack={op,resolve,reject};});
  try{return (await limit(Promise.all([this.radio.write(CTRL,p,true),answer]),this.timeout))[1];}
  catch(e){if(!(e instanceof RemoteError))this.closed=true;throw e;}
  finally{this.ack=null;}
 }
 async transfer(bytes:Uint8Array,progress?:(done:number,total:number)=>void):Promise<void>{
  const generation=this.generation;this.assertCurrent(generation);
  const start=new Uint8Array(5);view(start).setUint32(0,bytes.length,true);start[4]=2;
  let ack=await this.control(1,start);
  if(!ack[1])throw new RemoteError(view(ack).getUint16(2,true));
  if(view(ack).getUint32(4,true)!==0)throw new Error('开始位置异常');
  for(let sent=0;sent<bytes.length;){
   const block=bytes.subarray(sent,sent+32768),verify=new Uint8Array(8);
   view(verify).setUint32(0,block.length,true);view(verify).setUint32(4,crc32(block),true);
   for(let attempt=0;attempt<6;attempt++){
    for(let off=0;off<block.length;off+=20){
     this.assertCurrent(generation);
     try{await limit(this.radio.write(DATA,block.subarray(off,off+20),false),this.timeout);}
     catch(e){this.closed=true;this.generation++;throw e;}
     this.assertCurrent(generation);
    }
    ack=await this.control(4,verify);const committed=view(ack).getUint32(4,true),error=view(ack).getUint16(2,true);
    if(ack[1]){if(committed!==sent+block.length)throw new Error('设备进度异常');break;}
    if(committed!==sent||![0x104,0x109].includes(error)||attempt===5)throw new RemoteError(error);
   }
   sent+=block.length;progress?.(sent,bytes.length);
  }
  ack=await this.control(2);
  if(!ack[1])throw new RemoteError(view(ack).getUint16(2,true));
  if(view(ack).getUint32(4,true)!==bytes.length)throw new Error('完成位置异常');
 }
 async close():Promise<void>{
  this.closed=true;this.generation++;this.unsubscribe();this.pending?.reject(new Error('已断开'));this.ack?.reject(new Error('已断开'));await this.radio.close();
 }
}

/** Empty legacy receipts complete immediately; tokens require device-side consent. */
export async function confirmedOperation(link:Pick<InstallLink,'management'>,opcode:number,payload:Uint8Array,options:{pollMs?:number;timeoutMs?:number}={}):Promise<Uint8Array>{
 if(opcode!==PREPARE&&opcode!==UNINSTALL)throw new Error('操作不支持设备确认');
 let raw=await link.management(opcode,payload);if(!raw.length)return raw;
 if(raw.length!==8)throw new Error('设备确认凭据长度异常');
 let v=view(raw);const kind=opcode===PREPARE?2:1,token=v.getUint32(4,true);
 if(v.getUint16(0,true)!==1||raw[2]!==kind||raw[3]||!token)throw new Error('设备确认凭据异常');
 const request=new Uint8Array(4);view(request).setUint32(0,token,true);const deadline=Date.now()+(options.timeoutMs??20000);
 while(Date.now()<deadline){
  raw=await link.management(MOBILE_STATUS,request);if(raw.length!==12)throw new Error('设备确认状态长度异常');
  v=view(raw);const state=raw[3],result=v.getUint16(8,true);
  if(v.getUint16(0,true)!==1||raw[2]!==kind||v.getUint32(4,true)!==token||v.getUint16(10,true)||state<1||state>5)throw new Error('设备确认令牌或状态异常');
  if(state===3){if(result)throw new RemoteError(result);return new Uint8Array();}
  if(result!==6)throw new Error('等待确认的结果异常');
  if(state===4||state===5)throw new RemoteError(result);
  await new Promise(resolve=>setTimeout(resolve,options.pollMs??250));
 }
 throw new Error('设备确认超时');
}
export async function appCover(link:Pick<InstallLink,'management'>,identity:Uint8Array,chunkSize=206){
 const id=identity.slice();if((id.length!==68&&id.length!==72)||!Number.isInteger(chunkSize)||chunkSize<1||chunkSize>206)throw new Error('封面请求异常');
 const check=new Uint8Array(72);check.set(id);if(id.length===68)view(check).setUint32(68,256,true);checkedInfo(check);
 await queryHello(link,CAP_COVER_MOBILE_CONFIRM);
 const data=new Uint8Array(133232);let digest:Uint8Array|undefined;
 for(let offset=0;offset<data.length;){
  const request=new Uint8Array(74);request.set(id.subarray(0,68));view(request).setUint32(68,offset,true);view(request).setUint16(72,chunkSize,true);
  const raw=await link.management(APP_COVER,request);if(raw.length<48)throw new Error('封面回复过短');
  const v=view(raw),count=v.getUint16(12,true),hash=raw.slice(16,48);
  if(v.getUint16(0,true)!==1||v.getUint16(2,true)!==1||v.getUint32(4,true)!==133232||v.getUint32(8,true)!==offset||v.getUint16(14,true)||count!==Math.min(chunkSize,data.length-offset)||raw.length!==48+count||(digest&&!equal(hash,digest)))throw new Error('封面边界或元数据异常');
  digest=hash;data.set(raw.subarray(48),offset);offset+=count;
 }
 const v=view(data),magic=String.fromCharCode(...data.subarray(0,8));
 if(magic!=='TRCOV001'||v.getUint16(8,true)!==1||v.getUint16(10,true)!==1||v.getUint32(12,true)!==32||v.getUint16(16,true)!==210||v.getUint16(18,true)!==210||v.getUint16(20,true)!==150||v.getUint16(22,true)!==150||v.getUint32(24,true)!==88200||v.getUint32(28,true)!==45000||!equal(sha256(data),digest!))throw new Error('封面尺寸或 SHA-256 不匹配');
 return {codec:1,size:data.length,sha256:hex(digest!),data,main_pixels:data.slice(32,88232),side_pixels:data.slice(88232)};
}

/** Portable SHA-256 for miniapp runtimes without Web Crypto. */
export function sha256(data:Uint8Array):Uint8Array {
 const k=[0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2];
 const h=[0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19];
 const bytes=new Uint8Array(Math.ceil((data.length+9)/64)*64);bytes.set(data);bytes[data.length]=128;
 const v=new DataView(bytes.buffer);v.setUint32(bytes.length-8,Math.floor(data.length/0x20000000));v.setUint32(bytes.length-4,data.length*8);
 const rotate=(x:number,n:number)=>(x>>>n)|(x<<(32-n)),w=new Int32Array(64);
 for(let off=0;off<bytes.length;off+=64){
  for(let i=0;i<16;i++)w[i]=v.getUint32(off+4*i);
  for(let i=16;i<64;i++){const x=w[i-15],y=w[i-2];w[i]=(rotate(x,7)^rotate(x,18)^(x>>>3))+w[i-16]+(rotate(y,17)^rotate(y,19)^(y>>>10))+w[i-7];}
  let [a,b,c,d,e,f,g,z]=h;
  for(let i=0;i<64;i++){const t1=(z+(rotate(e,6)^rotate(e,11)^rotate(e,25))+((e&f)^(~e&g))+k[i]+w[i])|0,t2=((rotate(a,2)^rotate(a,13)^rotate(a,22))+((a&b)^(a&c)^(b&c)))|0;z=g;g=f;f=e;e=(d+t1)|0;d=c;c=b;b=a;a=(t1+t2)|0;}
  [a,b,c,d,e,f,g,z].forEach((x,i)=>h[i]=(h[i]+x)|0);
 }
 const result=new Uint8Array(32),out=new DataView(result.buffer);h.forEach((x,i)=>out.setUint32(i*4,x));return result;
}
