#include "svc_wifi.h"
#include "svc_ota_wire.h"
#include "svc_apps_internal.h"
#include "svc_transfer_internal.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#define HEADER_SIZE 14U
#define FRAME_MAX (HEADER_SIZE+OTA_WIRE_MAX+4U)
static const char *TAG="ota_usb";
static SemaphoreHandle_t lock;
static atomic_bool enabled;
static bool allow_wifi_profile;
static uint8_t *buffer;
static size_t used;
static int64_t last_byte,frame_started,disconnected_since;
static svc_ota_wire_t wire={.channel=SVC_TRANSFER_USB};
static portMUX_TYPE init_lock=portMUX_INITIALIZER_UNLOCKED;
#if !CONFIG_MAGIE_EEDB
static TaskHandle_t worker;
#endif

static bool ensure_lock(void) {
    if(lock) return true;
    SemaphoreHandle_t created=xSemaphoreCreateMutex();
    if(!created) return false;
    portENTER_CRITICAL(&init_lock);
    if(!lock) {lock=created;created=NULL;}
    portEXIT_CRITICAL(&init_lock);
    if(created) vSemaphoreDelete(created);
    return true;
}
/* 驱动一次入队整帧，日志不能插入帧内。不要持接收锁等待 stdio 全局锁。 */
static void reply(uint8_t type,uint32_t sequence,const uint8_t *payload,size_t length) {
    uint8_t frame[HEADER_SIZE+4+254+4];
    memcpy(frame,"EEOT",4);frame[4]=1;frame[5]=type|0x80;
    svc_ota_wire_put(frame+6,sequence);svc_ota_wire_put(frame+10,length);
    memcpy(frame+HEADER_SIZE,payload,length);
    svc_ota_wire_put(frame+HEADER_SIZE+length,esp_rom_crc32_le(0,frame+4,HEADER_SIZE-4+length));
    int64_t deadline=esp_timer_get_time()+1000000;
    while(esp_timer_get_time()<deadline) {
        int sent=usb_serial_jtag_write_bytes(frame,HEADER_SIZE+length+4,0);
        if(sent==(int)(HEADER_SIZE+length+4)) return;
        /* 驱动只接受整个缓冲区或零；异常短写放弃，由客户端重试。 */
        if(sent!=0) return;
        vTaskDelay(1);
    }
}
static void resync(void) {
    size_t shift=1;
    while(shift+4<=used && memcmp(buffer+shift,"EEOT",4)) shift++;
    if(shift+4>used) shift=used>3?used-3:1;
    used-=shift;memmove(buffer,buffer+shift,used);
}
static void parse(void) {
    while(used>=4) {
        if(memcmp(buffer,"EEOT",4)) {
            resync();continue;
        }
        if(used<HEADER_SIZE) return;
        uint32_t length=svc_ota_wire_u32(buffer+10);
        if(buffer[4]!=1 || length>OTA_WIRE_MAX) {
            resync();continue;
        }
        size_t total=HEADER_SIZE+length+4;
        if(used<total) return;
        uint32_t crc=esp_rom_crc32_le(0,buffer+4,HEADER_SIZE-4+length);
        if(crc!=svc_ota_wire_u32(buffer+HEADER_SIZE+length)) {
            resync();continue;
        }
        uint8_t ack[4+254];size_t ack_size=16;
        if(buffer[5]==OTA_INFO) ack_size=svc_ota_wire_info(length,ack,sizeof(ack));
        else if(buffer[5]==OTA_WIFI_PROFILE) {
            esp_err_t err = allow_wifi_profile ? svc_wifi_store(buffer + HEADER_SIZE, length)
                                               : ESP_ERR_INVALID_STATE;
            svc_ota_wire_put(ack, err);
            ack_size = 4;
        }
        else if(buffer[5]==OTA_WIFI_OFFER) {
            svc_ota_wifi_offer_t offer;
            esp_err_t err = length ? ESP_ERR_INVALID_ARG : allow_wifi_profile ?
                            svc_ota_request_wifi_offer(&offer) : ESP_ERR_INVALID_STATE;
            svc_ota_wire_put(ack, err);
            ack_size = 4;
            if (err == ESP_OK) {
                memcpy(ack + ack_size, offer.ipv4, sizeof(offer.ipv4));
                memcpy(ack + ack_size + sizeof(offer.ipv4), offer.key, sizeof(offer.key));
                ack_size += sizeof(offer.ipv4) + sizeof(offer.key);
            }
        }
        else if(buffer[5]==OTA_RESULT_ACK) {
            esp_err_t result=ESP_ERR_INVALID_ARG;
            if(length==72) {
                const uint8_t *p=buffer+HEADER_SIZE;
                tinyrt_app_info_t app={0};
                memcpy(app.id.app_id,p,32);app.id.version=svc_ota_wire_u32(p+32);
                memcpy(app.id.sha256,p+36,32);app.package_size=svc_ota_wire_u32(p+68);
                result=svc_apps_receive_confirm(&app);
            }
            svc_ota_wire_put(ack,result);ack_size=4;
        }
        else if(buffer[5]==OTA_MANAGEMENT) {
            uint16_t size=254;
            uint8_t op=length?buffer[HEADER_SIZE]:0;
            uint16_t status=TINYRT_INVALID_ARGUMENT;
            if(length && length<=257 && svc_apps_owns_ble() && (op==0x10 || op==0x12 || op==0x13 || op==0x19 || op==0x1b || op==0x1f || op==0x20))
                status=svc_transfer_management(SVC_TRANSFER_USB,op,buffer+HEADER_SIZE+1,length-1,ack+4,&size);
            else size=0;
            svc_ota_wire_put(ack,status);ack_size=4+size;
        }
        else svc_ota_wire_request(&wire,buffer[5],buffer+HEADER_SIZE,length,ack);
        reply(buffer[5],svc_ota_wire_u32(buffer+6),ack,ack_size);
        used-=total;memmove(buffer,buffer+total,used);
    }
}
/* 持锁调用：喂入一批字节（可为 0），并推进半帧、断线与会话超时。 */
static void ingest_locked(const uint8_t *incoming,int n) {
    int64_t now=esp_timer_get_time();
    if(used && (now-last_byte>5000000 || now-frame_started>10000000)) {
        ESP_LOGW(TAG,"partial frame timeout: used=%u offset=%lu",(unsigned)used,(unsigned long)wire.offset);
        /* 丢弃半帧后允许发送端重试；会话仅由独立的 45 秒超时终止。 */
        used=0;
    }
    if(n>0) {
        last_byte=esp_timer_get_time();
        for(int i=0;i<n;i++) {
            if(used==FRAME_MAX) used=0;
            if(!used) frame_started=last_byte;
            buffer[used++]=incoming[i];
            parse();
        }
    }
    /* SOF 检测可能短暂误报；持续断开且没有数据 1 秒才结束会话。 */
    now=esp_timer_get_time();
    if(n>0 || usb_serial_jtag_is_connected()) disconnected_since=0;
    else if(!disconnected_since) disconnected_since=now;
    else if(now-disconnected_since>=1000000) {
        if(wire.state==1) {
            ESP_LOGW(TAG,"USB disconnected: offset=%lu buffered=%u",(unsigned long)wire.offset,(unsigned)used);
            svc_ota_wire_reset(&wire);used=0;
        }
        svc_transfer_disconnected(SVC_TRANSFER_USB);
    }
    svc_transfer_expire();
    svc_ota_wire_expire(&wire);
}
#if !CONFIG_MAGIE_EEDB
static bool receive_once(void) {
    if(!lock || !atomic_load(&enabled)) return false;
    xSemaphoreTake(lock,portMAX_DELAY);
    if(!enabled) {xSemaphoreGive(lock);return false;}
    uint8_t incoming[256];
    ingest_locked(incoming,usb_serial_jtag_read_bytes(incoming,sizeof(incoming),pdMS_TO_TICKS(10)));
    xSemaphoreGive(lock);
    return true;
}
#endif
bool svc_ota_usb_ingest(const uint8_t *data,int length) {
    if(!lock || !atomic_load(&enabled)) return false;
    xSemaphoreTake(lock,portMAX_DELAY);
    if(enabled) ingest_locked(data,length);
    bool owned=enabled;
    xSemaphoreGive(lock);
    return owned;
}
#if !CONFIG_MAGIE_EEDB
static void receive_task(void *arg) {
    (void)arg;
    /* 通知可先于等待到达；停用后不再周期唤醒。 */
    for(;;) if(!receive_once()) ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
}
#endif
esp_err_t svc_ota_usb_start(bool firmware) {
    if(!ensure_lock()) return ESP_ERR_NO_MEM;
    xSemaphoreTake(lock,portMAX_DELAY);
    esp_err_t err=ESP_OK;
    if(enabled) goto done;
    if(!buffer) buffer=malloc(FRAME_MAX);
    if(!buffer) {err=ESP_ERR_NO_MEM;goto done;}
    if(!usb_serial_jtag_is_driver_installed()) {
        usb_serial_jtag_driver_config_t config=USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
        config.rx_buffer_size=4096;config.tx_buffer_size=1024;
        err=usb_serial_jtag_driver_install(&config);
        if(err!=ESP_OK) goto done;
#if CONFIG_VFS_SUPPORT_IO && CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG_ENABLED
        usb_serial_jtag_vfs_use_driver();
#endif
    }
    svc_ota_wire_reset(&wire);used=0;disconnected_since=0;
    allow_wifi_profile=firmware;
    enabled=true;
#if !CONFIG_MAGIE_EEDB
    /* FINISH 同步执行 RSA 验签，沿用 BLE host 已验证的 12 KiB 栈预算。 */
    if(!worker && xTaskCreate(receive_task,"ota_usb",12288,NULL,3,&worker)!=pdPASS) {
        enabled=false;err=ESP_ERR_NO_MEM;
    }
#endif
done:
#if !CONFIG_MAGIE_EEDB
    /* 首次创建与重复启动都唤醒；与 enabled 更新共用接收锁。 */
    if(err==ESP_OK && enabled && worker) xTaskNotifyGive(worker);
#endif
    xSemaphoreGive(lock);return err;
}
esp_err_t svc_ota_usb_stop(void) {
    if(!lock) return ESP_OK;
    /* 先关轮询入口，避免接收任务在另一核反复抢回锁，饿死等待退出的 UI。 */
    atomic_store(&enabled,false);
    /* 与 receive_once 共用锁：返回时已经没有正在写入的请求。 */
    xSemaphoreTake(lock,portMAX_DELAY);
    enabled=false;svc_ota_wire_reset(&wire);used=0;disconnected_since=0;
    free(buffer);buffer=NULL;
    xSemaphoreGive(lock);return ESP_OK;
}
