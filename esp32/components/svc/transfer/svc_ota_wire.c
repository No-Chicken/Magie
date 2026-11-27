#include "svc_ota_wire.h"
#include "svc_device_info.h"
#include "svc_transfer_internal.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include <string.h>

uint32_t svc_ota_wire_u32(const uint8_t *p) {
    return p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
}
void svc_ota_wire_put(uint8_t *p, uint32_t n) {
    for (int i=0; i<4; i++) p[i]=(uint8_t)(n>>(8*i));
}
size_t svc_ota_wire_info(size_t request_size,uint8_t *reply,size_t capacity) {
    if(!reply || capacity<4) return 0;
    size_t length=request_size?0:svc_device_info_json((char *)reply+4,capacity-4);
    svc_ota_wire_put(reply,length?ESP_OK:request_size?ESP_ERR_INVALID_ARG:ESP_ERR_NO_MEM);
    return 4+length;
}
void svc_ota_wire_reset(svc_ota_wire_t *w) {
    if (w->session && w->state==1) svc_transfer_abort(w->channel,w->session);
    svc_ota_transport_connected(w->channel,false);
    w->session=w->total=w->offset=w->state=w->start_nonce=0;
    w->last_request=0;
    w->error=ESP_OK;
}
void svc_ota_wire_expire(svc_ota_wire_t *w) {
    if (w->state==1 && esp_timer_get_time()-w->last_request>OTA_TRANSFER_IDLE_US) {
        svc_transfer_abort(w->channel,w->session);
        svc_ota_transport_connected(w->channel,false);
        w->state=3;
        w->error=ESP_ERR_TIMEOUT;
    }
}
void svc_ota_wire_request(svc_ota_wire_t *w,uint8_t type,const uint8_t *p,size_t n,uint8_t r[16]) {
    esp_err_t err=ESP_ERR_INVALID_ARG;
    svc_ota_wire_expire(w);
    if (type==OTA_QUERY && n==0) err=ESP_OK;
    else if(type==OTA_ERASE && n==1) err=svc_transfer_erase(w->channel,p[0]);
    else if(type==OTA_START && n==9) {
        uint32_t total=svc_ota_wire_u32(p+1);
        uint32_t nonce=svc_ota_wire_u32(p+5);
        if(p[0]>=BLE_OTA_TARGET_COUNT) err=ESP_ERR_NOT_SUPPORTED;
        else if(!nonce) err=ESP_ERR_INVALID_ARG;
        else if(w->session && w->total==total && w->start_nonce==nonce && w->target==p[0] && (w->state==1 || w->state==2)) err=ESP_OK;
        else if(w->state==1 || (w->state==2 && w->target!=BLE_OTA_TARGET_ASSET)) err=ESP_ERR_INVALID_STATE;
        else {
            uint32_t session=0;
            err=svc_transfer_begin(w->channel,p[0],total,&session);
            if(err==ESP_OK) {
                w->session=session;w->total=total;w->offset=0;w->state=1;w->start_nonce=nonce;
                w->error=ESP_OK;w->target=p[0];
                svc_ota_transport_connected(w->channel,true);
            }
        }
    } else if(n>=4 && svc_ota_wire_u32(p)==w->session && w->session) {
        if(type==OTA_DATA && n>12 && n<=OTA_WIRE_MAX && w->state==1) {
            uint32_t offset=svc_ota_wire_u32(p+4),crc=svc_ota_wire_u32(p+8);
            err=esp_rom_crc32_le(0,p+12,(uint32_t)(n-12))==crc ?
                svc_transfer_write(w->channel,w->session,offset,p+12,n-12):ESP_ERR_INVALID_CRC;
            if(err==ESP_OK) w->offset=offset+(uint32_t)(n-12);
        } else if(type==OTA_FINISH && n==4) {
            if(w->state==3) err=w->error?w->error:ESP_ERR_INVALID_STATE;
            else {
                err=svc_transfer_finish(w->channel,w->session);
                /* 终止错误统一进入核心 FAILED，UI 快照保留错误与已收进度。 */
                if(err!=ESP_OK) svc_transfer_abort(w->channel,w->session);
                w->error=err;
                w->state=err==ESP_OK?2:3;
            }
        } else if(type==OTA_CANCEL && n==4) {
            err=w->state==3?ESP_OK:svc_transfer_abort(w->channel,w->session);
            if(err==ESP_OK) w->state=3;
        } else if(type==OTA_STATUS && n==4) {
            svc_ota_status_t status;
            if(svc_ota_status_get(&status)==ESP_OK && status.transport==w->channel &&
               status.state==SVC_OTA_STATE_FAILED) {
                w->state=3;w->error=status.err;
            }
            err=w->state==3?w->error:ESP_OK;
        }
    }
    if(err==ESP_OK) w->last_request=esp_timer_get_time();
    svc_ota_wire_put(r,err);
    /* 错误请求不能从响应取得另一个发送者的有效会话 token。 */
    svc_ota_wire_put(r+4,type==OTA_QUERY || err!=ESP_OK?0:w->session);
    svc_ota_wire_put(r+8,type==OTA_QUERY?SVC_OTA_BLOCK_MAX:w->offset);
    svc_ota_wire_put(r+12,type==OTA_QUERY?1:w->state);
}
