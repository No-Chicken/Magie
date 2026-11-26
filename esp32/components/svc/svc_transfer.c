#include "svc_transfer_internal.h"
#include "svc_apps_internal.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_random.h"
#include "esp_crc.h"
#include "esp_timer.h"
#include <stdatomic.h>

static SemaphoreHandle_t s_lock;
static const ble_ota_sink_t *s_sinks[BLE_OTA_TARGET_COUNT], *s_sink;
static bool s_open, s_finished, s_failed, s_wifi_mode;
static uint8_t s_target;
static uint32_t s_session, s_ble_session, s_offset, s_total, s_last_offset, s_last_size, s_last_crc;
static atomic_bool s_busy;
static bool s_reserved;
static int64_t s_reservation_until;
static atomic_int s_channel = SVC_TRANSFER_BLE;

svc_transfer_channel_t svc_transfer_channel(void) { return atomic_load(&s_channel); }
bool svc_transfer_usb_owned(void) {return atomic_load(&s_busy) && svc_transfer_channel()==SVC_TRANSFER_USB;}
static bool owns(svc_transfer_channel_t channel, uint32_t session)
{ return s_open && s_sink && session && session==s_session && channel==atomic_load(&s_channel); }

esp_err_t svc_transfer_begin(svc_transfer_channel_t channel, uint8_t target,
                             uint32_t total, uint32_t *session)
{
    if (!session || !svc_transfer_channel_valid(channel)) return ESP_ERR_INVALID_ARG;
    *session=0;
    if (channel == SVC_TRANSFER_WIFI && target != BLE_OTA_TARGET_APP) return ESP_ERR_NOT_SUPPORTED;
    if (!s_lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock,portMAX_DELAY);
    esp_err_t err=ESP_ERR_INVALID_STATE;
    if (!s_open || (channel == SVC_TRANSFER_WIFI) != s_wifi_mode) goto done;
    if (s_reserved && channel!=atomic_load(&s_channel)) goto done;
    if (s_sink && !(s_finished && s_target==BLE_OTA_TARGET_ASSET && target==s_target && channel==atomic_load(&s_channel))) goto done;
    if (target>=BLE_OTA_TARGET_COUNT || !s_sinks[target]) {err=ESP_ERR_NOT_SUPPORTED;goto done;}
    const ble_ota_sink_t *sink=s_sinks[target];
    atomic_store(&s_channel,channel);
    atomic_store(&s_busy,true);
    err=sink->begin(sink->ctx,total);
    if (err!=ESP_OK) {atomic_store(&s_busy,s_sink!=NULL);goto done;}
    if(channel==SVC_TRANSFER_USB) ble_ota_pause_advertising(true);
    s_sink=sink;s_target=target;s_total=total;s_offset=s_last_size=0;s_finished=s_failed=false;
    uint32_t next;
    do {next=esp_random();} while (!next || next==s_session);
    s_session=next;*session=next;
done:
    xSemaphoreGive(s_lock);return err;
}

uint16_t svc_transfer_management(svc_transfer_channel_t channel,uint8_t op,
    const uint8_t *data,uint16_t length,uint8_t *reply,uint16_t *reply_length)
{
    if(channel==SVC_TRANSFER_WIFI || !s_lock) {*reply_length=0;return TINYRT_BUSY;}
    xSemaphoreTake(s_lock,portMAX_DELAY);
    uint16_t result=TINYRT_BUSY;
    bool prepare=op==0x13 || op==0x20;
    bool mutation=prepare || (op>=0x14 && op<=0x16);
    if(!s_open || s_wifi_mode || (mutation && (!s_sinks[BLE_OTA_TARGET_PACKAGE] ||
        ((s_sink || s_reserved) && channel!=atomic_load(&s_channel))))) {
        *reply_length=0;
    } else {
        result=svc_apps_management((void *)1,op,data,length,reply,reply_length);
        if(prepare && result==TINYRT_OK && svc_apps_owns_ble()) {
            s_reserved=true;s_reservation_until=esp_timer_get_time()+45000000;
            atomic_store(&s_channel,channel);atomic_store(&s_busy,true);
            if(channel==SVC_TRANSFER_USB) ble_ota_pause_advertising(true);
        }
    }
    xSemaphoreGive(s_lock);return result;
}

esp_err_t svc_transfer_write(svc_transfer_channel_t channel, uint32_t session,
                             uint32_t offset, const void *data, size_t length)
{
    if (!data || !length || length>BLE_OTA_CHUNK_SIZE) return ESP_ERR_INVALID_ARG;
    if (!s_lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock,portMAX_DELAY);
    esp_err_t err=ESP_ERR_INVALID_STATE;
    if (!owns(channel,session) || s_finished || s_failed) goto done;
    uint32_t crc=esp_crc32_le(0,data,(uint32_t)length);
    if (s_last_size && offset==s_last_offset) {
        err=length==s_last_size && crc==s_last_crc ? ESP_OK : ESP_ERR_INVALID_ARG;goto done;
    }
    if (offset!=s_offset) {err=ESP_ERR_INVALID_ARG;goto done;}
    if (s_total && (offset>s_total || length>s_total-offset)) {err=ESP_ERR_INVALID_SIZE;goto done;}
    err=s_sink->write(s_sink->ctx,data,length);
    if (err==ESP_OK) {s_last_offset=offset;s_last_size=(uint32_t)length;s_last_crc=crc;s_offset+=(uint32_t)length;}
    else {s_failed=true;s_sink->abort(s_sink->ctx);}
done:
    xSemaphoreGive(s_lock);return err;
}

esp_err_t svc_transfer_finish(svc_transfer_channel_t channel, uint32_t session)
{
    if (!s_lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock,portMAX_DELAY);
    esp_err_t err=ESP_ERR_INVALID_STATE;
    if (!owns(channel,session) || s_failed) goto done;
    if (s_finished) {err=ESP_OK;goto done;}
    if (!s_offset || (s_total && s_offset!=s_total)) {
        s_sink->abort(s_sink->ctx);s_failed=true;err=ESP_ERR_INVALID_SIZE;goto done;
    }
    err=s_sink->finish(s_sink->ctx);
    s_finished=err==ESP_OK;s_failed=err!=ESP_OK;
    if (s_failed) s_sink->abort(s_sink->ctx);
done:
    xSemaphoreGive(s_lock);return err;
}

esp_err_t svc_transfer_abort(svc_transfer_channel_t channel, uint32_t session)
{
    if (!s_lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock,portMAX_DELAY);
    esp_err_t err=ESP_ERR_INVALID_STATE;
    if (owns(channel,session)) {
        /* 保留终态直到用户重试/离页；迟到的断连不能覆盖成功。 */
        if (!s_finished && !s_failed) {s_sink->abort(s_sink->ctx);s_failed=true;}
        err=ESP_OK;
    }
    xSemaphoreGive(s_lock);return err;
}

esp_err_t svc_transfer_erase(svc_transfer_channel_t channel, uint8_t target)
{
    if (channel == SVC_TRANSFER_WIFI) return ESP_ERR_NOT_SUPPORTED;
    if (!s_lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock,portMAX_DELAY);
    esp_err_t err=ESP_ERR_INVALID_STATE;
    if (s_open && !s_wifi_mode && !s_sink && !s_reserved) {
        const ble_ota_sink_t *sink=target<BLE_OTA_TARGET_COUNT?s_sinks[target]:NULL;
        atomic_store(&s_channel,channel);
        err=sink && sink->erase_all?sink->erase_all(sink->ctx):ESP_ERR_NOT_SUPPORTED;
    }
    xSemaphoreGive(s_lock);return err;
}

static esp_err_t begin(void *ctx,uint32_t total)
{ return svc_transfer_begin(SVC_TRANSFER_BLE,(uint8_t)(uintptr_t)ctx,total,&s_ble_session); }
static esp_err_t write(void *ctx,const void *data,size_t length)
{ (void)ctx;return svc_transfer_write(SVC_TRANSFER_BLE,s_ble_session,s_offset,data,length); }
static esp_err_t finish(void *ctx)
{ (void)ctx;return svc_transfer_finish(SVC_TRANSFER_BLE,s_ble_session); }
static void abort_transfer(void *ctx)
{ (void)ctx;svc_transfer_abort(SVC_TRANSFER_BLE,s_ble_session); }
static esp_err_t erase(void *ctx)
{ return svc_transfer_erase(SVC_TRANSFER_BLE,(uint8_t)(uintptr_t)ctx); }
static ble_ota_sink_t s_wrapped[BLE_OTA_TARGET_COUNT];

/* PREPARE 只短暂占用元数据；未开始传输时断连/超时恢复双通道待命。 */
static void release_reservation(void)
{
    svc_apps_sink_abort(NULL);
    s_reserved=false;atomic_store(&s_busy,false);
    ble_ota_pause_advertising(false);
}
void svc_transfer_expire(void)
{
    if(!s_lock) return;
    xSemaphoreTake(s_lock,portMAX_DELAY);
    if(s_reserved && !s_sink && esp_timer_get_time()>=s_reservation_until) release_reservation();
    xSemaphoreGive(s_lock);
}
void svc_transfer_disconnected(svc_transfer_channel_t channel)
{
    if(!s_lock) return;
    xSemaphoreTake(s_lock,portMAX_DELAY);
    if(s_reserved && !s_sink && channel==atomic_load(&s_channel)) release_reservation();
    else if(channel==SVC_TRANSFER_BLE && (!atomic_load(&s_busy) || svc_transfer_channel()==SVC_TRANSFER_BLE))
        svc_apps_sink_abort(NULL);
    xSemaphoreGive(s_lock);
}

esp_err_t svc_transfer_close_idle(void)
{
    if(!s_lock) return ESP_OK;
    xSemaphoreTake(s_lock,portMAX_DELAY);
    esp_err_t err=atomic_load(&s_busy)?ESP_ERR_INVALID_STATE:ESP_OK;
    if(err==ESP_OK) s_open=false; /* 先阻止新 START，再由所属服务关闭适配器。 */
    xSemaphoreGive(s_lock);return err;
}

esp_err_t svc_transfer_open(const ble_ota_sink_t *sinks[BLE_OTA_TARGET_COUNT])
{
    /* 启停由页面所属服务串行执行；回调从不调用 open/close。 */
    if (!s_lock) s_lock=xSemaphoreCreateMutex();
    if (!s_lock) return ESP_ERR_NO_MEM;
    xSemaphoreTake(s_lock,portMAX_DELAY);
    if (s_open) {xSemaphoreGive(s_lock);return ESP_ERR_INVALID_STATE;}
    for(unsigned i=0;i<BLE_OTA_TARGET_COUNT;i++) s_sinks[i]=sinks[i];
    atomic_store(&s_busy,false);
    s_wifi_mode=false;
    s_open=true;s_sink=NULL;s_ble_session=0;s_finished=s_failed=s_reserved=false;
    atomic_store(&s_channel,SVC_TRANSFER_BLE);
    const ble_ota_sink_t *wrapped[BLE_OTA_TARGET_COUNT]={0};
    for (unsigned i=0;i<BLE_OTA_TARGET_COUNT;i++) if (sinks[i]) {
        s_wrapped[i]=(ble_ota_sink_t){.begin=begin,.write=write,.finish=finish,.abort=abort_transfer,
            .erase_all=sinks[i]->erase_all?erase:NULL,.ctx=(void *)(uintptr_t)i};
        wrapped[i]=&s_wrapped[i];
    }
    xSemaphoreGive(s_lock);
    return ble_ota_start(wrapped);
}

/* 固件页已原子关闭空闲窗口并停完 BLE/USB，此时只恢复固件 sink。 */
esp_err_t svc_transfer_resume_wifi(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool ready = !s_open && !s_sink && !s_reserved && s_sinks[BLE_OTA_TARGET_APP];
    if (ready) {
        s_wifi_mode = s_open = true;
        atomic_store(&s_channel, SVC_TRANSFER_WIFI);
    }
    xSemaphoreGive(s_lock);
    return ready ? ESP_OK : ESP_ERR_INVALID_STATE;
}

esp_err_t svc_transfer_close(void)
{
    /* BLE stop 会回调 abort，必须在操作锁外等待。 */
    esp_err_t err=ble_ota_stop();
    if (err!=ESP_OK || !s_lock) return err;
    xSemaphoreTake(s_lock,portMAX_DELAY);
    if (s_sink && !s_finished && !s_failed) s_sink->abort(s_sink->ctx);
    atomic_store(&s_busy,false);
    s_sink=NULL;s_open=false;s_ble_session=0;
    for(unsigned i=0;i<BLE_OTA_TARGET_COUNT;i++) s_sinks[i]=NULL;
    xSemaphoreGive(s_lock);return ESP_OK;
}

void svc_transfer_reset(void)
{
    if(!s_lock) return;
    xSemaphoreTake(s_lock,portMAX_DELAY);
    if(s_sink && !s_finished && !s_failed) s_sink->abort(s_sink->ctx);
    s_sink=NULL;s_reserved=s_finished=s_failed=false;s_ble_session=0;
    atomic_store(&s_busy,false);
    xSemaphoreGive(s_lock);
    ble_ota_pause_advertising(false);
}
