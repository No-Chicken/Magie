#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "svc_ota_wire.h"
#define ESP_ERR_INVALID_CRC 0x109
#define ESP_ERR_TIMEOUT 0x107
static int64_t now;
static unsigned starts,writes,finishes,aborts;
static bool core_handle;
static esp_err_t finish_error;
static svc_ota_status_t core_status={.transport=SVC_TRANSFER_USB};
esp_err_t svc_ota_status_get(svc_ota_status_t *status) {*status=core_status;return ESP_OK;}
int64_t esp_timer_get_time(void) {return now;}
uint32_t esp_rom_crc32_le(uint32_t crc,const uint8_t *data,uint32_t length) {
    crc=~crc;
    while(length--) {
        crc^=*data++;
        for(unsigned i=0;i<8;i++) crc=(crc>>1)^((crc&1)?0xedb88320U:0);
    }
    return ~crc;
}
esp_err_t svc_transfer_begin(svc_transfer_channel_t channel,uint8_t target,uint32_t total,uint32_t *session) {
    if(target!=0) return ESP_ERR_NOT_SUPPORTED;
    assert(channel==SVC_TRANSFER_USB);assert(total==5);
    if(core_handle) return ESP_ERR_INVALID_STATE;
    core_handle=true;core_status.state=SVC_OTA_STATE_RECEIVING;core_status.err=ESP_OK;
    starts++;*session=123;return ESP_OK;
}
esp_err_t svc_transfer_write(svc_transfer_channel_t channel,uint32_t session,uint32_t offset,const void *data,size_t length) {
    assert(channel==SVC_TRANSFER_USB);assert(session==123);assert(offset==0);
    assert(length==5);assert(!memcmp(data,"image",5));writes++;return ESP_OK;
}
esp_err_t svc_transfer_finish(svc_transfer_channel_t channel,uint32_t session) {
    assert(channel==SVC_TRANSFER_USB);assert(session==123);finishes++;
    if(finish_error) return finish_error; /* incomplete finish leaves the real core handle alive */
    core_handle=false;return ESP_OK;
}
esp_err_t svc_transfer_abort(svc_transfer_channel_t channel,uint32_t session) {
    assert(channel==SVC_TRANSFER_USB);assert(session==123);aborts++;core_handle=false;return ESP_OK;
}
void svc_ota_transport_connected(svc_transfer_channel_t channel,bool connected) {(void)channel;(void)connected;}
esp_err_t svc_ota_session_fail(svc_transfer_channel_t channel,uint32_t session,esp_err_t error) {
    esp_err_t result=svc_transfer_abort(channel,session);
    core_status.state=SVC_OTA_STATE_FAILED;core_status.err=error;
    return result;
}
static bool info_overflow;
size_t svc_device_info_json(char *data,size_t capacity) {
    const char *json="{\"schema\":1,\"firmware\":\"0.1.0\"}";
    size_t size=strlen(json);
    if(info_overflow || capacity<=size) return 0;
    memcpy(data,json,size+1);return size;
}


int main(void) {
    uint8_t info[258];
    size_t info_size=svc_ota_wire_info(0,info,sizeof(info));
    assert(info_size>4 && svc_ota_wire_u32(info)==ESP_OK && !memcmp(info+4,"{\"schema\":1",11));
    assert(starts==0 && writes==0 && finishes==0 && aborts==0);
    assert(svc_ota_wire_info(1,info,sizeof(info))==4 && svc_ota_wire_u32(info)==ESP_ERR_INVALID_ARG);
    info_overflow=true;
    assert(svc_ota_wire_info(0,info,sizeof(info))==4 && svc_ota_wire_u32(info)!=ESP_OK);
    info_overflow=false;
    svc_ota_wire_t wire={.channel=SVC_TRANSFER_USB};
    uint8_t ack[16],start[9]={0},block[17]={0},token[4];
    svc_ota_wire_put(start+1,5);svc_ota_wire_put(start+5,99);
    svc_ota_wire_request(&wire,OTA_QUERY,NULL,0,ack);
    assert(svc_ota_wire_u32(ack)==ESP_OK && svc_ota_wire_u32(ack+8)==32768);
    svc_ota_wire_request(&wire,OTA_START,start,sizeof(start),ack);
    svc_ota_wire_request(&wire,OTA_START,start,sizeof(start),ack);
    assert(starts==1 && wire.session==123);
    svc_ota_wire_put(start+5,100);
    svc_ota_wire_request(&wire,OTA_START,start,sizeof(start),ack);
    assert(svc_ota_wire_u32(ack)==ESP_ERR_INVALID_STATE && starts==1 && svc_ota_wire_u32(ack+4)==0);
    svc_ota_wire_put(token,124);
    svc_ota_wire_request(&wire,OTA_CANCEL,token,sizeof(token),ack);
    assert(svc_ota_wire_u32(ack)!=ESP_OK && aborts==0);
    svc_ota_wire_put(block,123);memcpy(block+12,"image",5);
    svc_ota_wire_request(&wire,OTA_DATA,block,sizeof(block),ack);
    assert(svc_ota_wire_u32(ack)==ESP_ERR_INVALID_CRC && writes==0);
    svc_ota_wire_put(block+8,esp_rom_crc32_le(0,block+12,5));
    svc_ota_wire_request(&wire,OTA_DATA,block,sizeof(block),ack);
    assert(writes==1 && svc_ota_wire_u32(ack+8)==5);
    svc_ota_wire_put(token,123);
    svc_ota_wire_request(&wire,OTA_FINISH,token,sizeof(token),ack);
    svc_ota_wire_request(&wire,OTA_FINISH,token,sizeof(token),ack);
    assert(svc_ota_wire_u32(ack)==ESP_OK && wire.state==2 && finishes==2);
    svc_ota_wire_reset(&wire);assert(aborts==0);
    svc_ota_wire_request(&wire,OTA_START,start,sizeof(start),ack);
    now=45000001;
    svc_ota_wire_expire(&wire);assert(aborts==1 && wire.state==3);
    svc_ota_wire_request(&wire,OTA_FINISH,token,sizeof(token),ack);
    assert(svc_ota_wire_u32(ack)!=ESP_OK && finishes==2);
    /* 提前 FINISH 必须清理仍活着的 Flash handle，不必退出接收页就能重试。 */
    svc_ota_wire_request(&wire,OTA_START,start,sizeof(start),ack);
    assert(svc_ota_wire_u32(ack)==ESP_OK && core_handle);
    finish_error=ESP_ERR_INVALID_ARG;
    unsigned before_abort=aborts;
    svc_ota_wire_request(&wire,OTA_FINISH,token,sizeof(token),ack);
    assert(svc_ota_wire_u32(ack)==ESP_ERR_INVALID_ARG && wire.state==3);
    assert(aborts==before_abort+1 && !core_handle);
    svc_ota_wire_request(&wire,OTA_FINISH,token,sizeof(token),ack);
    assert(svc_ota_wire_u32(ack)==ESP_ERR_INVALID_ARG && aborts==before_abort+1);
    svc_ota_wire_request(&wire,OTA_STATUS,token,sizeof(token),ack);
    assert(svc_ota_wire_u32(ack)==ESP_ERR_INVALID_ARG && svc_ota_wire_u32(ack+12)==3);
    svc_ota_wire_request(&wire,OTA_CANCEL,token,sizeof(token),ack);
    assert(svc_ota_wire_u32(ack)==ESP_OK && aborts==before_abort+1);
    svc_ota_wire_put(start+5,101);
    svc_ota_wire_request(&wire,OTA_START,start,sizeof(start),ack);
    assert(svc_ota_wire_u32(ack)==ESP_OK && core_handle);
    core_status.state=SVC_OTA_STATE_FAILED;core_status.err=ESP_FAIL;
    core_handle=false;
    svc_ota_wire_request(&wire,OTA_STATUS,token,sizeof(token),ack);
    assert(svc_ota_wire_u32(ack)==(uint32_t)ESP_FAIL && wire.state==3);
    svc_ota_wire_reset(&wire);
    start[0]=1;
    svc_ota_wire_request(&wire,OTA_START,start,sizeof(start),ack);
    assert(svc_ota_wire_u32(ack)==ESP_ERR_NOT_SUPPORTED);
    puts("OTA wire session, replay, CRC and timeout tests passed");return 0;
}

esp_err_t svc_transfer_erase(svc_transfer_channel_t channel,uint8_t target) {(void)channel;(void)target;return ESP_OK;}
