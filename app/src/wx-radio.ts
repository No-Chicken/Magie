import {CTRL,MGMT,SVC,DeviceLink,Radio} from './protocol.js';
declare const wx:any;
function call(name:string,args:Record<string,unknown>={}):Promise<any>{
 return new Promise((resolve,reject)=>{
  const timer=setTimeout(()=>reject(new Error('蓝牙操作超时')),30000);
  wx[name]({...args,success:(v:any)=>{clearTimeout(timer);resolve(v);},fail:(e:any)=>{clearTimeout(timer);reject(new Error(e.errMsg??'蓝牙操作失败'));}});
 });
}
export async function scan(found:(devices:any[])=>void):Promise<()=>void>{
 await call('openBluetoothAdapter',{mode:'central'});
 const handler=(e:any)=>found(e.devices??[]);wx.onBluetoothDeviceFound(handler);
 try{await call('startBluetoothDevicesDiscovery',{services:[SVC],allowDuplicatesKey:false});}
 catch(e){wx.offBluetoothDeviceFound(handler);throw e;}
 return ()=>{wx.offBluetoothDeviceFound(handler);wx.stopBluetoothDevicesDiscovery({});};
}
export async function connect(deviceId:string):Promise<DeviceLink>{
 await call('openBluetoothAdapter',{mode:'central'});
 await call('createBLEConnection',{deviceId,timeout:20000});
 let event:((e:any)=>void)|undefined;
 try{
  const services=await call('getBLEDeviceServices',{deviceId});
  const service=services.services.find((s:any)=>s.uuid.toLowerCase()===SVC);
  if(!service)throw new Error('设备固件尚不支持应用安装');
  const serviceId=service.uuid;
  const result=await call('getBLEDeviceCharacteristics',{deviceId,serviceId});
  const chars=new Map<string,string>(result.characteristics.map((c:any)=>[c.uuid.toLowerCase(),c.uuid]));
  for(const uuid of [CTRL,MGMT,SVC.replace('e411-','e413-')])if(!chars.has(uuid))throw new Error('缺少安装通道');
  const listeners=new Set<(uuid:string,p:Uint8Array)=>void>();
  event=(e:any)=>{if(e.deviceId===deviceId&&e.serviceId.toLowerCase()===SVC)for(const fn of listeners)fn(e.characteristicId.toLowerCase(),new Uint8Array(e.value));};
  wx.onBLECharacteristicValueChange(event);
  for(const uuid of [CTRL,MGMT])await call('notifyBLECharacteristicValueChange',{deviceId,serviceId,characteristicId:chars.get(uuid),state:true});
  // Some Android stacks cannot write immediately after CCC subscription.
  await new Promise(resolve=>setTimeout(resolve,200));
  const radio:Radio={
   async write(uuid,bytes,response){
    const value=new Uint8Array(bytes).buffer;
    await call('writeBLECharacteristicValue',{deviceId,serviceId,characteristicId:chars.get(uuid),value,writeType:response?'write':'writeNoResponse'});
   },
   subscribe(listener){listeners.add(listener);return ()=>listeners.delete(listener);},
   async close(){listeners.clear();if(event)wx.offBLECharacteristicValueChange(event);try{await call('closeBLEConnection',{deviceId});}catch{};}
  };
  return new DeviceLink(radio);
 }catch(e){if(event)wx.offBLECharacteristicValueChange(event);wx.closeBLEConnection({deviceId});throw e;}
}
