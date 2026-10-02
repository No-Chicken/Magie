import {install,confirmedOperation,LAUNCH,UNINSTALL,QUERY,directoryRecords,equal,RemoteError} from '../../protocol.js';
import {connect,scan} from '../../wx-radio.js';
import {title,packageBase64,infoHex} from '../../example.js';
declare const wx:any;declare const Page:any;
const info=()=>new Uint8Array((infoHex.match(/../g)??[]).map(b=>parseInt(b,16)));
Page({
 data:{title,devices:[] as any[],selected:'',status:'打开吧唧的绑定入口，按提示完成首次配对',busy:false,progress:0,ready:!!packageBase64,installed:false},
 stopScan:null as null|(()=>void),
 async search(){
  if(this.data.busy)return;this.stopScan?.();this.setData({devices:[],status:'正在查找附近的吧唧'});
  try{this.stopScan=await scan((devices:any[])=>{
   const list=[...this.data.devices];for(const device of devices)if(!list.some((d:any)=>d.deviceId===device.deviceId))list.push(device);
   this.setData({devices:list,status:list.length?'请选择自己的吧唧':'正在查找附近的吧唧'});
  });}catch(e){this.setData({status:String(e)});}
 },
 async select(e:any){
  if(this.data.busy)return;this.stopScan?.();this.stopScan=null;
  const selected=e.currentTarget.dataset.id;this.setData({selected:'',installed:false,progress:0,status:'连接时，请在系统弹窗输入吧唧显示的六位数字'});
  await this.run(async()=>{
   const link=await connect(selected);try{
    const records=await directoryRecords(link),wanted=info();
    const installed=records.some(record=>equal(record,wanted));
    this.setData({selected,installed,progress:installed?100:0,status:`已连接，设备有 ${records.length} 个应用`});
   }finally{await link.close();}
  });
 },
 async run(action:()=>Promise<void>){
  if(this.data.busy)return;this.setData({busy:true});
  try{await action();}catch(e){this.setData({status:String(e)});}finally{this.setData({busy:false});}
 },
 async install(){
  if(!this.data.selected||!packageBase64)return;
  await this.run(async()=>{
   this.setData({status:'正在安装',progress:0});
   const result=await install(()=>connect(this.data.selected),{bytes:new Uint8Array(wx.base64ToArrayBuffer(packageBase64)),info:info()},
    (done,total)=>this.setData({progress:Math.floor(done*100/total),status:done===total?'正在确认安装结果':'正在安装'}));
   this.setData({status:result==='already-installed'?'已经安装此版本':'安装成功，可在吧唧上打开',installed:true,progress:100});
  });
 },
 async launch(){await this.run(async()=>{const link=await connect(this.data.selected);try{await link.management(LAUNCH,info().subarray(0,68));this.setData({status:'应用已在吧唧上打开'});}finally{await link.close();}});},
 async uninstall(){await this.run(async()=>{const link=await connect(this.data.selected);try{
  await confirmedOperation(link,UNINSTALL,info().subarray(0,68));
  try{const result=await link.management(QUERY,info().subarray(0,68));throw new Error(equal(result,info())?'卸载尚未完成':'设备确认回复异常，无法确认卸载');}
  catch(e){if(!(e instanceof RemoteError)||e.status!==8)throw e;}
  this.setData({status:'已卸载',installed:false,progress:0});
 }finally{await link.close();}});},
 onHide(){this.stopScan?.();this.stopScan=null;},
 onUnload(){this.stopScan?.();this.stopScan=null;}
});
