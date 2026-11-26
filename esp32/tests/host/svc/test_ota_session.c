#include "esp_crc.h"
#include "fake_ota.h"
#include "svc_ota_wire.h"
#include "svc_ota_transport.h"
#include "svc_transfer_internal.h"
#include "svc_apps.h"
#include <string.h>
static bool info_overflow;
size_t svc_device_info_json(char *data,size_t capacity) {
    const char *json="{\"schema\":1,\"firmware\":\"0.1.0\"}";
    size_t size=strlen(json);
    if(info_overflow || capacity<=size) return 0;
    memcpy(data,json,size+1);return size;
}


static uint32_t open_session(svc_transfer_channel_t channel,unsigned total) {uint32_t id=0;CHECK(svc_ota_enable(true)==ESP_OK);CHECK(svc_ota_session_begin(channel,total,&id)==ESP_OK&&id);return id;}
static uint32_t thread_session;
static esp_err_t package_begin(void *ctx,uint32_t total) {(void)ctx;(void)total;return ESP_OK;}
static esp_err_t package_write(void *ctx,const void *p,size_t n) {(void)ctx;(void)p;(void)n;return ESP_OK;}
static esp_err_t package_finish(void *ctx) {(void)ctx;return ESP_OK;}
static void package_abort(void *ctx) {(void)ctx;}
static int writer(void *unused) {(void)unused;CHECK(svc_ota_session_write(SVC_TRANSFER_USB,thread_session,0,"abcd",4)==ESP_OK);return 0;}
static atomic_bool closer_started,closer_done;
static int closer(void *unused) {(void)unused;atomic_store(&closer_started,true);CHECK(svc_ota_disable()==ESP_OK);atomic_store(&closer_done,true);return 0;}
int main(void) {
 CHECK(svc_ota_mark_valid()==ESP_OK);CHECK(snapshot_lock!=NULL);
 uint32_t id=open_session(SVC_TRANSFER_USB,8),other=0;
 svc_ota_status_t status;
 CHECK(svc_ota_session_fail(SVC_TRANSFER_BLE,id,ESP_ERR_TIMEOUT)==ESP_ERR_INVALID_STATE);
 CHECK(svc_ota_session_fail(SVC_TRANSFER_USB,id+1,ESP_ERR_TIMEOUT)==ESP_ERR_INVALID_STATE);
 CHECK(svc_ota_session_fail(SVC_TRANSFER_USB,id,ESP_OK)==ESP_ERR_INVALID_ARG);
 CHECK(svc_ota_status_get(&status)==ESP_OK&&status.state==SVC_OTA_STATE_RECEIVING&&status.err==ESP_OK&&fake_ota_handle);
 CHECK(svc_ota_session_begin(SVC_TRANSFER_BLE,8,&other)==ESP_ERR_INVALID_STATE);
 CHECK(!svc_transfer_channel_valid(SVC_TRANSFER_COUNT));
 CHECK(svc_ota_session_begin(SVC_TRANSFER_USB,8,&other)==ESP_ERR_INVALID_STATE);
 CHECK(svc_ota_session_write(SVC_TRANSFER_USB,id+1,0,"abcd",4)==ESP_ERR_INVALID_STATE);
 CHECK(svc_ota_session_abort(SVC_TRANSFER_BLE,id)==ESP_ERR_INVALID_STATE);
 CHECK(svc_ota_session_write(SVC_TRANSFER_USB,id,4,"abcd",4)!=ESP_OK);
 CHECK(svc_ota_session_write(SVC_TRANSFER_USB,id,0,"abcd",4)==ESP_OK);
 int count=write_count;
 CHECK(svc_ota_session_write(SVC_TRANSFER_USB,id,0,"abcd",4)==ESP_OK&&write_count==count);
 CHECK(svc_ota_session_write(SVC_TRANSFER_USB,id,0,"abce",4)!=ESP_OK);
 CHECK(boot_count==0&&end_count==0);
 CHECK(svc_ota_session_write(SVC_TRANSFER_USB,id,4,"efghi",5)!=ESP_OK);
 CHECK(svc_ota_session_write(SVC_TRANSFER_USB,id,4,"efgh",4)==ESP_OK);
 end_error=ESP_FAIL;
 CHECK(svc_ota_session_finish(SVC_TRANSFER_USB,id)==ESP_FAIL&&boot_count==0);
 CHECK(svc_ota_session_fail(SVC_TRANSFER_USB,id,ESP_ERR_TIMEOUT)==ESP_OK);
 CHECK(svc_ota_status_get(&status)==ESP_OK&&status.state==SVC_OTA_STATE_FAILED&&status.err==ESP_FAIL);
 CHECK(svc_ota_session_write(SVC_TRANSFER_USB,id,8,"a",1)!=ESP_OK);
 CHECK(svc_ota_disable()==ESP_OK);end_error=0;
 id=open_session(SVC_TRANSFER_BLE,4);
 CHECK(svc_ota_session_write(SVC_TRANSFER_BLE,id,0,"good",4)==ESP_OK);
 CHECK(svc_ota_session_finish(SVC_TRANSFER_BLE,id)==ESP_OK&&boot_count==1);
 CHECK(svc_ota_session_fail(SVC_TRANSFER_BLE,id,ESP_ERR_TIMEOUT)==ESP_ERR_INVALID_STATE);
 CHECK(svc_ota_session_finish(SVC_TRANSFER_BLE,id)==ESP_OK&&boot_count==1);
 CHECK(svc_ota_disable()==ESP_OK);
 CHECK(svc_ota_status_get(&status)==ESP_OK&&status.state==SVC_OTA_STATE_SUCCESS);
 CHECK(svc_ota_enable(true)==ESP_OK);
 CHECK(svc_ota_session_begin(SVC_TRANSFER_USB,target.size+1,&other)!=ESP_OK);
 CHECK(svc_ota_session_begin(SVC_TRANSFER_USB,0,&other)!=ESP_OK);
 CHECK(svc_ota_session_begin(SVC_TRANSFER_USB,4,&other)==ESP_OK&&other!=id);
 CHECK(svc_ota_session_abort(SVC_TRANSFER_USB,id)==ESP_ERR_INVALID_STATE);
 CHECK(svc_ota_session_abort(SVC_TRANSFER_USB,other)==ESP_OK);
 CHECK(svc_ota_session_fail(SVC_TRANSFER_USB,other,ESP_ERR_TIMEOUT)==ESP_ERR_INVALID_STATE);
 CHECK(svc_ota_disable()==ESP_OK);
 thread_session=open_session(SVC_TRANSFER_USB,4);
 atomic_store(&hold_write,true);thrd_t wt,ct;CHECK(thrd_create(&wt,writer,NULL)==thrd_success);
 while(!atomic_load(&write_entered))thrd_yield();
 CHECK(svc_ota_status_get(&status)==ESP_OK&&status.state==SVC_OTA_STATE_RECEIVING);
 CHECK(thrd_create(&ct,closer,NULL)==thrd_success);
 while(!atomic_load(&closer_started))thrd_yield();
 CHECK(!atomic_load(&closer_done));atomic_store(&release_write,true);
 thrd_join(wt,NULL);thrd_join(ct,NULL);
 CHECK(svc_ota_session_finish(SVC_TRANSFER_USB,thread_session)==ESP_ERR_INVALID_STATE);
 CHECK(abort_count>=2);
 atomic_store(&hold_write,false);
 CHECK(svc_ota_enable(true)==ESP_OK);
 svc_ota_wire_t wire={.channel=SVC_TRANSFER_USB};
 uint8_t start[9]={0},ack[16],block[16]={0},token[4];
 svc_ota_wire_put(start+1,8);svc_ota_wire_put(start+5,777);
 svc_ota_wire_request(&wire,OTA_START,start,sizeof(start),ack);
 CHECK(svc_ota_wire_u32(ack)==ESP_OK);
 svc_ota_wire_put(block,wire.session);memcpy(block+12,"half",4);
 svc_ota_wire_put(block+8,esp_crc32_le(0,block+12,4));
 svc_ota_wire_request(&wire,OTA_DATA,block,sizeof(block),ack);
 CHECK(svc_ota_wire_u32(ack)==ESP_OK);
 svc_ota_wire_put(token,wire.session);
 svc_ota_wire_request(&wire,OTA_FINISH,token,sizeof(token),ack);
 CHECK(svc_ota_wire_u32(ack)==ESP_ERR_INVALID_SIZE && !fake_ota_handle);
 CHECK(svc_ota_status_get(&status)==ESP_OK && status.state==SVC_OTA_STATE_FAILED &&
       status.err==ESP_ERR_TIMEOUT && status.received==4 && status.total==8);
 CHECK(svc_transfer_begin(SVC_TRANSFER_BLE,0,8,&other)==ESP_ERR_INVALID_STATE);
 CHECK(svc_ota_disable()==ESP_OK);
 CHECK(svc_ota_enable(true)==ESP_OK);
 uint32_t first=0,second=0;
 CHECK(svc_transfer_begin(SVC_TRANSFER_USB,0,4,&first)==ESP_OK);
 svc_ota_wifi_offer_t offer;
 CHECK(svc_ota_request_wifi_offer(&offer)==ESP_ERR_INVALID_STATE && ble_enabled && fake_ota_handle);
 CHECK(svc_ota_close_idle()==ESP_ERR_INVALID_STATE && fake_ota_handle);
 CHECK(svc_transfer_begin(SVC_TRANSFER_BLE,0,4,&second)==ESP_ERR_INVALID_STATE && !second);
 CHECK(svc_transfer_write(SVC_TRANSFER_BLE,first,0,"good",4)==ESP_ERR_INVALID_STATE);
 CHECK(svc_transfer_write(SVC_TRANSFER_USB,first,0,"good",4)==ESP_OK);
 CHECK(svc_transfer_finish(SVC_TRANSFER_USB,first)==ESP_OK);
 CHECK(svc_transfer_abort(SVC_TRANSFER_BLE,first)==ESP_ERR_INVALID_STATE);
 CHECK(svc_transfer_finish(SVC_TRANSFER_USB,first)==ESP_OK);
 CHECK(svc_ota_disable()==ESP_OK);
 CHECK(svc_ota_enable(true)==ESP_OK);
 CHECK(svc_transfer_begin(SVC_TRANSFER_BLE,1,4,&second)==ESP_ERR_NOT_SUPPORTED);
 CHECK(svc_transfer_begin(SVC_TRANSFER_BLE,0,4,&second)==ESP_OK && second!=first);
 CHECK(svc_transfer_abort(SVC_TRANSFER_USB,first)==ESP_ERR_INVALID_STATE);
 CHECK(svc_transfer_begin(SVC_TRANSFER_USB,0,4,&first)==ESP_ERR_INVALID_STATE);
 CHECK(svc_ota_disable()==ESP_OK);
 CHECK(svc_ota_enable(true)==ESP_OK);
 CHECK(svc_transfer_begin(SVC_TRANSFER_BLE,0,8,&second)==ESP_OK);
 CHECK(svc_transfer_write(SVC_TRANSFER_BLE,second,0,"half",4)==ESP_OK);
 CHECK(svc_transfer_finish(SVC_TRANSFER_BLE,second)==ESP_ERR_INVALID_SIZE);
 CHECK(!fake_ota_handle);
 CHECK(svc_ota_status_get(&status)==ESP_OK && status.state==SVC_OTA_STATE_FAILED);
 CHECK(svc_ota_disable()==ESP_OK);
 CHECK(svc_ota_enable(true)==ESP_OK);
 CHECK(svc_transfer_begin(SVC_TRANSFER_WIFI,BLE_OTA_TARGET_APP,4,&first)==ESP_ERR_INVALID_STATE);
 CHECK(svc_ota_request_wifi_offer(&offer)==ESP_ERR_NOT_FINISHED && !ble_enabled);
 CHECK(svc_ota_request_wifi_offer(&offer)==ESP_ERR_NOT_FINISHED && !ble_enabled);
 CHECK(svc_transfer_begin(SVC_TRANSFER_WIFI,BLE_OTA_TARGET_APP,4,&first)==ESP_OK);
 CHECK(svc_transfer_begin(SVC_TRANSFER_BLE,BLE_OTA_TARGET_APP,4,&second)==ESP_ERR_INVALID_STATE);
 CHECK(svc_transfer_begin(SVC_TRANSFER_USB,BLE_OTA_TARGET_APP,4,&second)==ESP_ERR_INVALID_STATE);
 CHECK(svc_transfer_write(SVC_TRANSFER_WIFI,first,0,"good",4)==ESP_OK);
 int before_boot=boot_count;
 end_error=ESP_FAIL;
 CHECK(svc_transfer_finish(SVC_TRANSFER_WIFI,first)==ESP_FAIL && boot_count==before_boot);
 end_error=ESP_OK;
 CHECK(svc_ota_disable()==ESP_OK);
 extern bool test_apps_owned,test_management_ok;
 extern unsigned test_prepare_aborts;
 test_apps_owned=test_management_ok=true;
 const ble_ota_sink_t pkg={.begin=package_begin,.write=package_write,.finish=package_finish,.abort=package_abort};
 const ble_ota_sink_t *sinks[BLE_OTA_TARGET_COUNT]={[BLE_OTA_TARGET_PACKAGE]=&pkg};
 uint8_t reply[8];uint16_t length=sizeof(reply);
 CHECK(svc_transfer_open(sinks)==ESP_OK);
 CHECK(svc_transfer_begin(SVC_TRANSFER_WIFI,BLE_OTA_TARGET_PACKAGE,4,&first)==ESP_ERR_NOT_SUPPORTED);
 CHECK(svc_transfer_erase(SVC_TRANSFER_WIFI,BLE_OTA_TARGET_ASSET)==ESP_ERR_NOT_SUPPORTED);
 CHECK(svc_transfer_management(SVC_TRANSFER_WIFI,0x20,NULL,0,reply,&length)==TINYRT_BUSY);
 length=sizeof(reply);
 CHECK(svc_transfer_management(SVC_TRANSFER_USB,0x20,NULL,0,reply,&length)==TINYRT_OK);
 CHECK(svc_transfer_management(SVC_TRANSFER_BLE,0x13,NULL,0,reply,&length)==TINYRT_BUSY);
 CHECK(svc_transfer_usb_owned());
 CHECK(svc_transfer_begin(SVC_TRANSFER_BLE,2,4,&first)==ESP_ERR_INVALID_STATE);
 svc_transfer_disconnected(SVC_TRANSFER_USB);
 CHECK(!svc_transfer_usb_owned() && test_prepare_aborts==1);
 CHECK(svc_transfer_management(SVC_TRANSFER_BLE,0x13,NULL,0,reply,&length)==TINYRT_OK);
 CHECK(svc_transfer_management(SVC_TRANSFER_USB,0x20,NULL,0,reply,&length)==TINYRT_BUSY);
 CHECK(svc_transfer_begin(SVC_TRANSFER_USB,2,4,&first)==ESP_ERR_INVALID_STATE);
 atomic_fetch_add(&test_clock,45000001);svc_transfer_expire();
 CHECK(test_prepare_aborts==2);
 CHECK(svc_transfer_begin(SVC_TRANSFER_USB,2,4,&first)==ESP_OK);
 CHECK(svc_transfer_close()==ESP_OK);
 CHECK(svc_transfer_open(sinks)==ESP_OK);
 CHECK(svc_transfer_close_idle()==ESP_OK);
 CHECK(svc_transfer_begin(SVC_TRANSFER_USB,2,4,&first)==ESP_ERR_INVALID_STATE);
 CHECK(svc_transfer_close()==ESP_OK);
 test_apps_owned=test_management_ok=false;
 puts("PASS session bounds, replay, signature ordering, cancellation and USB/BLE ownership");return 0;
}
