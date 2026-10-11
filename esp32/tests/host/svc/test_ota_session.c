#include "esp_crc.h"
#include "fake_ota.h"
#include "svc_ota_wire.h"
#include "svc_ota_transport.h"
#include <string.h>
static bool info_overflow;
size_t svc_device_info_json(char *data,size_t capacity) {
    const char *json="{\"schema\":1,\"firmware\":\"0.1.0\"}";
    size_t size=strlen(json);
    if(info_overflow || capacity<=size) return 0;
    memcpy(data,json,size+1);return size;
}


static uint32_t open_session(svc_transfer_channel_t channel,unsigned total) {uint32_t id=0;preference=channel;CHECK(svc_ota_enable()==ESP_OK);CHECK(svc_ota_session_begin(channel,total,&id)==ESP_OK&&id);return id;}
static uint32_t thread_session;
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
 CHECK(!svc_transfer_channel_valid((svc_transfer_channel_t)1));
 preference=(svc_transfer_channel_t)1;CHECK(svc_ota_enable()==ESP_ERR_INVALID_ARG);preference=SVC_TRANSFER_USB;
 CHECK(svc_ota_session_begin(SVC_TRANSFER_USB,8,&other)==ESP_ERR_INVALID_STATE);
 CHECK(svc_ota_session_write(SVC_TRANSFER_USB,id+1,0,"abcd",4)==ESP_ERR_INVALID_STATE);
 CHECK(svc_ota_session_abort(SVC_TRANSFER_BLE,id)==ESP_ERR_INVALID_STATE);
 CHECK(svc_ota_session_write(SVC_TRANSFER_USB,id,4,"abcd",4)!=ESP_OK);
 CHECK(svc_ota_session_write(SVC_TRANSFER_USB,id,0,"abcd",4)==ESP_OK);
 int count=write_count;
 CHECK(svc_ota_session_write(SVC_TRANSFER_USB,id,0,"abcd",4)==ESP_OK&&write_count==count);
 CHECK(svc_ota_session_write(SVC_TRANSFER_USB,id,0,"abce",4)!=ESP_OK);
 CHECK(svc_ota_session_finish(SVC_TRANSFER_USB,id)!=ESP_OK&&boot_count==0&&end_count==0);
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
 preference=SVC_TRANSFER_USB;CHECK(svc_ota_enable()==ESP_OK);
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
 preference=SVC_TRANSFER_USB;CHECK(svc_ota_enable()==ESP_OK);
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
       status.err==ESP_ERR_INVALID_SIZE && status.received==4 && status.total==8);
 svc_ota_wire_request(&wire,OTA_CANCEL,token,sizeof(token),ack);
 svc_ota_wire_put(start+5,778);
 svc_ota_wire_request(&wire,OTA_START,start,sizeof(start),ack);
 CHECK(svc_ota_wire_u32(ack)==ESP_OK && fake_ota_handle);
 CHECK(svc_ota_status_get(&status)==ESP_OK && status.state==SVC_OTA_STATE_RECEIVING && status.err==ESP_OK);
 atomic_fetch_add(&test_clock,45000001);
 svc_ota_wire_expire(&wire);
 CHECK(!fake_ota_handle && svc_ota_status_get(&status)==ESP_OK &&
       status.state==SVC_OTA_STATE_FAILED && status.err==ESP_ERR_TIMEOUT && status.total==8);
 uint32_t expired_session=wire.session;
 svc_ota_wire_put(start+5,779);
 svc_ota_wire_request(&wire,OTA_START,start,sizeof(start),ack);
 CHECK(svc_ota_wire_u32(ack)==ESP_OK && fake_ota_handle);
 CHECK(svc_ota_session_fail(SVC_TRANSFER_USB,expired_session,ESP_ERR_TIMEOUT)==ESP_ERR_INVALID_STATE);
 svc_ota_wire_put(token,wire.session);
 svc_ota_wire_request(&wire,OTA_CANCEL,token,sizeof(token),ack);
 CHECK(svc_ota_status_get(&status)==ESP_OK && status.state==SVC_OTA_STATE_WAITING && status.err==ESP_OK);
 CHECK(svc_ota_disable()==ESP_OK);
 puts("PASS OTA session ownership, bounds, replay, signature ordering and write/cancel concurrency");return 0;
}
