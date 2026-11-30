#include "svc_transfer_internal.h"
#include "tinyrt_store.h" /* Management wire status codes. */
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_random.h"
#include "esp_crc.h"
#include "esp_timer.h"
#include <stdatomic.h>

static SemaphoreHandle_t s_lock;
static const ble_ota_sink_t *s_sinks[BLE_OTA_TARGET_COUNT], *s_sink;
static enum { CLOSED, OPENING, OPEN, CLOSE_REQUESTED, STOPPING } s_window;
static bool s_input_only;
static bool s_finished, s_failed;
typedef struct {
    svc_transfer_channel_t channel;
    bool mutation;
} management_call_t;
/* 指向调用方仍在栈上的请求，只在仲裁锁内访问。清除指针使迟到的回复失效。 */
static const management_call_t *s_management;
static _Atomic(const svc_transfer_management_ops_t *) s_manager;
static uint8_t s_target;
static uint32_t s_session, s_ble_session, s_offset, s_total, s_last_offset, s_last_size, s_last_crc;
static atomic_bool s_busy;
static bool s_reserved;
static int64_t s_reservation_until;
static atomic_int s_channel = SVC_TRANSFER_BLE;

svc_transfer_channel_t svc_transfer_channel(void) { return atomic_load(&s_channel); }
bool svc_transfer_usb_owned(void) {return atomic_load(&s_busy) && svc_transfer_channel()==SVC_TRANSFER_USB;}
void svc_transfer_register_management(const svc_transfer_management_ops_t *permanent)
{
    atomic_store(&s_manager,permanent);
}
static void invalidate_management(void)
{
    const svc_transfer_management_ops_t *ops=atomic_load(&s_manager);
    if (ops) ops->invalidate();
}
static bool owns(svc_transfer_channel_t channel, uint32_t session)
{ return s_window==OPEN && s_sink && session && session==s_session && channel==atomic_load(&s_channel); }

esp_err_t svc_transfer_begin(svc_transfer_channel_t channel, uint8_t target,
                             uint32_t total, uint32_t *session)
{
    if (!session || !svc_transfer_channel_valid(channel)) return ESP_ERR_INVALID_ARG;
    *session=0;
    if (!s_lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock,portMAX_DELAY);
    esp_err_t err=ESP_ERR_INVALID_STATE;
    if (s_window!=OPEN || (s_management && s_management->mutation)) goto done;
    if (s_reserved && channel!=atomic_load(&s_channel)) goto done;
    if (s_sink && !(s_finished && s_target==BLE_OTA_TARGET_ASSET && target==s_target && channel==atomic_load(&s_channel))) goto done;
    if (target>=BLE_OTA_TARGET_COUNT || !s_sinks[target]) {err=ESP_ERR_NOT_SUPPORTED;goto done;}
    const ble_ota_sink_t *sink=s_sinks[target];
    atomic_store(&s_channel,channel);
    atomic_store(&s_busy,true);
    err=sink->begin(sink->ctx,total);
    if (err!=ESP_OK) {atomic_store(&s_busy,s_sink!=NULL || s_reserved);goto done;}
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
    if (!reply_length) return TINYRT_INVALID_ARGUMENT;
    const svc_transfer_management_ops_t *ops=atomic_load(&s_manager);
    if(!ops || !s_lock) {*reply_length=0;return TINYRT_BUSY;}
    xSemaphoreTake(s_lock,portMAX_DELAY);
    management_call_t call={channel,ops->mutates(op)};
    if(s_window!=OPEN || s_input_only || s_management || (call.mutation && (!s_sinks[BLE_OTA_TARGET_PACKAGE] ||
        ((s_sink || s_reserved) && channel!=atomic_load(&s_channel))))) {
        *reply_length=0;
        xSemaphoreGive(s_lock);
        return TINYRT_BUSY;
    }
    s_management=&call;
    uint32_t epoch=ops->epoch();
    xSemaphoreGive(s_lock);
    bool reserve=false;
    uint16_t result=ops->request(epoch,op,data,length,reply,reply_length,&reserve);
    xSemaphoreTake(s_lock,portMAX_DELAY);
    if(s_management!=&call || epoch!=ops->epoch()) {
        if(s_management==&call) s_management=NULL;
        *reply_length=0;
        xSemaphoreGive(s_lock);
        return TINYRT_BUSY;
    }
    s_management=NULL;
    if(reserve && result==TINYRT_OK) {
        s_reserved=true;s_reservation_until=esp_timer_get_time()+45000000;
        atomic_store(&s_channel,channel);atomic_store(&s_busy,true);
        if(channel==SVC_TRANSFER_USB) ble_ota_pause_advertising(true);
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
    if (!s_lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock,portMAX_DELAY);
    esp_err_t err=ESP_ERR_INVALID_STATE;
    if (s_window==OPEN && !s_sink && !s_reserved && !(s_management && s_management->mutation)) {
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
    invalidate_management();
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
    bool cancelled=false;
    if(s_management && s_management->channel==channel) {
        cancelled=s_management->mutation;
        s_management=NULL;
    }
    if(s_reserved && !s_sink && channel==atomic_load(&s_channel)) release_reservation();
    else if(cancelled || (channel==SVC_TRANSFER_BLE && !svc_transfer_usb_owned() &&
        !(s_management && s_management->mutation && s_management->channel==SVC_TRANSFER_USB))) invalidate_management();
    xSemaphoreGive(s_lock);
}

esp_err_t svc_transfer_close_idle(void)
{
    if(!s_lock) return ESP_OK;
    xSemaphoreTake(s_lock,portMAX_DELAY);
    esp_err_t err=(s_window==OPENING || s_window==STOPPING || atomic_load(&s_busy) ||
        (s_management && s_management->mutation))?ESP_ERR_INVALID_STATE:ESP_OK;
    if(err==ESP_OK && s_window==OPEN) {
        s_management=NULL;
        s_window=CLOSE_REQUESTED;
    }
    xSemaphoreGive(s_lock);return err;
}

static esp_err_t open_window(const ble_ota_sink_t *sinks[BLE_OTA_TARGET_COUNT], bool input_only)
{
    /* 启停由页面所属服务串行执行；回调从不调用 open/close。 */
    if (!s_lock) s_lock=xSemaphoreCreateMutex();
    if (!s_lock) return ESP_ERR_NO_MEM;
    xSemaphoreTake(s_lock,portMAX_DELAY);
    if (s_window!=CLOSED) {xSemaphoreGive(s_lock);return ESP_ERR_INVALID_STATE;}
    s_input_only=input_only;
    for(unsigned i=0;i<BLE_OTA_TARGET_COUNT;i++) s_sinks[i]=sinks[i];
    atomic_store(&s_busy,false);
    s_window=OPENING;s_sink=NULL;s_ble_session=0;s_finished=s_failed=s_reserved=false;
    atomic_store(&s_channel,SVC_TRANSFER_BLE);
    const ble_ota_sink_t *wrapped[BLE_OTA_TARGET_COUNT]={0};
    for (unsigned i=0;i<BLE_OTA_TARGET_COUNT;i++) if (sinks[i]) {
        s_wrapped[i]=(ble_ota_sink_t){.begin=begin,.write=write,.finish=finish,.abort=abort_transfer,
            .erase_all=sinks[i]->erase_all?erase:NULL,.ctx=(void *)(uintptr_t)i};
        wrapped[i]=&s_wrapped[i];
    }
    xSemaphoreGive(s_lock);
    esp_err_t err=ble_ota_start(wrapped);
    xSemaphoreTake(s_lock,portMAX_DELAY);
    s_window=err==ESP_OK?OPEN:CLOSED;
    xSemaphoreGive(s_lock);
    return err;
}

esp_err_t svc_transfer_open(const ble_ota_sink_t *sinks[BLE_OTA_TARGET_COUNT])
{
    return open_window(sinks, false);
}

esp_err_t svc_transfer_open_input(void)
{
    const ble_ota_sink_t *sinks[BLE_OTA_TARGET_COUNT] = {0};
    return open_window(sinks, true);
}

static esp_err_t close_window(bool input_only)
{
    /* BLE stop 会回调 abort，必须在操作锁外等待。 */
    if (!s_lock) return input_only ? ESP_OK : ble_ota_stop();
    xSemaphoreTake(s_lock,portMAX_DELAY);
    if (input_only && (!s_input_only || s_window==CLOSED)) {
        xSemaphoreGive(s_lock);
        return ESP_OK;
    }
    if (s_window==OPENING || s_window==STOPPING) {
        xSemaphoreGive(s_lock);
        return ESP_ERR_INVALID_STATE;
    }
    s_window=STOPPING;
    s_management=NULL;
    if(s_sinks[BLE_OTA_TARGET_PACKAGE]) invalidate_management();
    xSemaphoreGive(s_lock);
    esp_err_t err=ble_ota_stop();
    xSemaphoreTake(s_lock,portMAX_DELAY);
    if (err!=ESP_OK) {
        s_window=CLOSE_REQUESTED;
        xSemaphoreGive(s_lock);
        return err;
    }
    if (s_sink && !s_finished && !s_failed) s_sink->abort(s_sink->ctx);
    atomic_store(&s_busy,false);
    s_sink=NULL;s_reserved=false;s_window=CLOSED;s_ble_session=0;
    for(unsigned i=0;i<BLE_OTA_TARGET_COUNT;i++) s_sinks[i]=NULL;
    xSemaphoreGive(s_lock);return ESP_OK;
}

esp_err_t svc_transfer_close(void) { return close_window(false); }
esp_err_t svc_transfer_close_input(void) { return close_window(true); }

void svc_transfer_reset(void)
{
    if(!s_lock) return;
    xSemaphoreTake(s_lock,portMAX_DELAY);
    s_management=NULL;
    if(s_sink && !s_finished && !s_failed) s_sink->abort(s_sink->ctx);
    else if(s_sinks[BLE_OTA_TARGET_PACKAGE]) invalidate_management();
    if(s_window==CLOSE_REQUESTED) s_window=OPEN; /* 接收窗口关闭后仍由应用大厅持有。 */
    s_sink=NULL;s_reserved=s_finished=s_failed=false;s_ble_session=0;
    atomic_store(&s_busy,false);
    ble_ota_pause_advertising(false);
    xSemaphoreGive(s_lock);
}
