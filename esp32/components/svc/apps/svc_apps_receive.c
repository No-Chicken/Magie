#include "svc_apps.h"
#include "svc_apps_internal.h"
#include "svc_transfer_internal.h"
#include "svc_ota_transport.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include <stdatomic.h>
#include <string.h>

/* 快照锁只保护内存。BLE 启停可能等待 host，不得放在临界区。 */
static portMUX_TYPE s_receive_lock = portMUX_INITIALIZER_UNLOCKED;
static svc_apps_receive_status_t s_receive;
static bool s_changing;
static enum { MGMT_CLOSED, MGMT_OPEN, MGMT_STOP_PENDING } s_management;
static bool s_remote_only;
static bool s_close_failed;
static atomic_bool s_expired;
static bool s_cleanup_scheduled;
static int64_t s_cleanup_retry_us;

static bool control_begin(void)
{
    portENTER_CRITICAL(&s_receive_lock);
    bool available = !s_changing;
    if (available) s_changing = true;
    portEXIT_CRITICAL(&s_receive_lock);
    return available;
}
static void control_end(void)
{
    portENTER_CRITICAL(&s_receive_lock);
    s_changing = false;
    portEXIT_CRITICAL(&s_receive_lock);
}
/* control_begin 串行化启停；停止失败仍持有资源，但不能把它交给新会话。 */
static esp_err_t stop_management(void)
{
    esp_err_t err = svc_transfer_close();
    portENTER_CRITICAL(&s_receive_lock);
    s_management = err == ESP_OK ? MGMT_CLOSED : MGMT_STOP_PENDING;
    portEXIT_CRITICAL(&s_receive_lock);
    return err;
}
bool svc_apps_owns_ble(void)
{
    portENTER_CRITICAL(&s_receive_lock);
    bool owned = s_receive.listening;
    portEXIT_CRITICAL(&s_receive_lock);
    return owned;
}
esp_err_t svc_apps_receive_status_get(svc_apps_receive_status_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    portENTER_CRITICAL(&s_receive_lock);
    *out = s_receive;
    portEXIT_CRITICAL(&s_receive_lock);
    return ESP_OK;
}
esp_err_t svc_apps_receive_open(void)
{
    if (!control_begin()) return ESP_ERR_INVALID_STATE;
    esp_err_t err = ESP_OK;
    svc_apps_status_t apps;
    if (s_management==MGMT_STOP_PENDING && (err=stop_management())!=ESP_OK) goto done;
    if (svc_apps_owns_ble()) {
        if (atomic_load(&s_expired) || s_close_failed) err = ESP_ERR_INVALID_STATE;
        goto done;
    }
    if (svc_apps_status_get(&apps) != ESP_OK || !apps.ready || (ble_ota_is_enabled() && s_management!=MGMT_OPEN)) {
        err = ESP_ERR_INVALID_STATE;
        goto done;
    }
    /* 独占接收会话仅注册 package；固件与素材入口继续由 OTA 页面管理。 */
    const ble_ota_sink_t *sinks[BLE_OTA_TARGET_COUNT] = {
        [BLE_OTA_TARGET_PACKAGE] = svc_apps_sink()
    };
    portENTER_CRITICAL(&s_receive_lock);
    memset(&s_receive, 0, sizeof(s_receive));
    s_receive.listening = true;
    s_receive.state = SVC_APPS_RECEIVE_WAITING;
    portEXIT_CRITICAL(&s_receive_lock);
    err = s_management==MGMT_OPEN ? ESP_OK : svc_transfer_open(sinks);
    if (err==ESP_OK) err=svc_ota_usb_start();
    if (err != ESP_OK) {
        /* 未启用也可能持有失败回滚/停止中的 port；必须按清理结果保留所有权。 */
        svc_ota_usb_stop();
        bool retained = false;
        if (s_management==MGMT_OPEN) svc_transfer_reset();
        else retained = svc_transfer_close() != ESP_OK;
        s_close_failed = retained;
        portENTER_CRITICAL(&s_receive_lock);
        s_receive.listening = retained;
        s_receive.state = SVC_APPS_RECEIVE_FAILED;
        s_receive.error = TINYRT_IO_ERROR;
        portEXIT_CRITICAL(&s_receive_lock);
    }
done:
    control_end();
    return err;
}
/* 由已经取得 control_begin 的生命周期调用者执行。 */
static esp_err_t close_receiver(void)
{
    esp_err_t err = ESP_OK;
    if (svc_apps_owns_ble()) {
        err = svc_ota_usb_stop();
        if (err==ESP_OK) {
            if(s_management==MGMT_OPEN) svc_transfer_reset();
            else err=svc_transfer_close();
        }
        s_close_failed = err != ESP_OK;
        if (err == ESP_OK) {
            portENTER_CRITICAL(&s_receive_lock);
            s_receive.listening = false;
            s_remote_only = false;
            s_expired = false;
            portEXIT_CRITICAL(&s_receive_lock);
        }
    }
    return err;
}
esp_err_t svc_apps_receive_close_idle(void)
{
    if (!control_begin()) return ESP_ERR_INVALID_STATE;
    esp_err_t err = svc_apps_owns_ble() ? svc_transfer_close_idle() : ESP_OK;
    if (err==ESP_OK) err=close_receiver();
    control_end();
    return err;
}
esp_err_t svc_apps_receive_close(void)
{
    if (!control_begin()) return ESP_ERR_INVALID_STATE;
    esp_err_t err = close_receiver();
    control_end();
    return err;
}

static void cleanup_expired(void *arg)
{
    (void)arg;
    if (control_begin()) {
        if (atomic_load(&s_expired)) (void)close_receiver();
        control_end();
    }
    portENTER_CRITICAL(&s_receive_lock);
    s_cleanup_scheduled = false;
    portEXIT_CRITICAL(&s_receive_lock);
    vTaskDelete(NULL);
}

void svc_apps_receive_reap_remote(bool revoke)
{
    if (!revoke && !atomic_load(&s_expired)) return;
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&s_receive_lock);
    if (revoke && s_remote_only && s_receive.listening && s_receive.state==SVC_APPS_RECEIVE_WAITING) {
        s_expired = true;
        s_receive.state = SVC_APPS_RECEIVE_INTERRUPTED;
        s_receive.error = TINYRT_BUSY;
    }
    bool schedule = s_expired && !s_cleanup_scheduled && now>=s_cleanup_retry_us;
    if (schedule) {
        s_cleanup_scheduled = true;
        s_cleanup_retry_us = now+1000000;
    }
    portEXIT_CRITICAL(&s_receive_lock);
    /* 工作线程负责回复 GATT RPC，自己等待 host 停止会互等。仅到期时才分配任务。 */
    if (schedule && xTaskCreate(cleanup_expired,"app_rx_close",4096,NULL,3,NULL)!=pdPASS) {
        portENTER_CRITICAL(&s_receive_lock);
        s_cleanup_scheduled = false;
        portEXIT_CRITICAL(&s_receive_lock);
    }
}
void svc_apps_receive_begin(const tinyrt_package_id_t *app, uint32_t total)
{
    portENTER_CRITICAL(&s_receive_lock);
    if (!s_receive.listening) { portEXIT_CRITICAL(&s_receive_lock); return; }
    s_receive.app = *app;
    s_receive.transport = svc_transfer_channel();
    s_receive.total = total;
    s_receive.received = 0;
    s_receive.queried = false;
    s_receive.acknowledged = false;
    s_receive.error = TINYRT_OK;
    s_receive.state = SVC_APPS_RECEIVE_DATA;
    portEXIT_CRITICAL(&s_receive_lock);
}
void svc_apps_receive_written(uint32_t size)
{
    portENTER_CRITICAL(&s_receive_lock);
    if (s_receive.listening && s_receive.state == SVC_APPS_RECEIVE_DATA && size <= s_receive.total - s_receive.received)
        s_receive.received += size;
    portEXIT_CRITICAL(&s_receive_lock);
}
void svc_apps_receive_verifying(void)
{
    portENTER_CRITICAL(&s_receive_lock);
    if (!s_receive.listening) { portEXIT_CRITICAL(&s_receive_lock); return; }
    s_receive.state = SVC_APPS_RECEIVE_VERIFYING;
    portEXIT_CRITICAL(&s_receive_lock);
}
void svc_apps_receive_result(tinyrt_status_t result)
{
    portENTER_CRITICAL(&s_receive_lock);
    if (!s_receive.listening) { portEXIT_CRITICAL(&s_receive_lock); return; }
    s_receive.state = result == TINYRT_OK ? SVC_APPS_RECEIVE_SUCCESS : SVC_APPS_RECEIVE_FAILED;
    s_receive.error = result;
    portEXIT_CRITICAL(&s_receive_lock);
}
void svc_apps_receive_interrupted(void)
{
    portENTER_CRITICAL(&s_receive_lock);
    if (!s_receive.listening) { portEXIT_CRITICAL(&s_receive_lock); return; }
    /* FINISH 后客户端正常断连不能抹掉成功；验签失败也保留原错误。 */
    if (s_receive.state == SVC_APPS_RECEIVE_DATA || s_receive.state == SVC_APPS_RECEIVE_VERIFYING) {
        s_receive.state = SVC_APPS_RECEIVE_INTERRUPTED;
        s_receive.error = TINYRT_IO_ERROR;
    }
    portEXIT_CRITICAL(&s_receive_lock);
}
void svc_apps_receive_queried(const tinyrt_package_id_t *app)
{
    portENTER_CRITICAL(&s_receive_lock);
    if (s_receive.listening && s_receive.state == SVC_APPS_RECEIVE_SUCCESS && !memcmp(app, &s_receive.app, sizeof(*app)))
        s_receive.queried = true;
    portEXIT_CRITICAL(&s_receive_lock);
}

esp_err_t svc_apps_receive_confirm(const tinyrt_app_info_t *app)
{
    if(!app) return ESP_ERR_INVALID_ARG;
    portENTER_CRITICAL(&s_receive_lock);
    bool match=s_receive.listening && s_receive.transport==SVC_TRANSFER_USB &&
        s_receive.state==SVC_APPS_RECEIVE_SUCCESS && app->package_size==s_receive.total &&
        !memcmp(&app->id,&s_receive.app,sizeof(app->id));
    if(match) s_receive.acknowledged=true;
    portEXIT_CRITICAL(&s_receive_lock);
    return match?ESP_OK:ESP_ERR_INVALID_STATE;
}

bool svc_apps_management_owns_ble(void) {
    portENTER_CRITICAL(&s_receive_lock);bool owned=s_management!=MGMT_CLOSED;portEXIT_CRITICAL(&s_receive_lock);return owned;
}
esp_err_t svc_apps_management_open(void) {
    if(!control_begin())return ESP_ERR_INVALID_STATE;
    esp_err_t e=ESP_OK;
    svc_apps_status_t apps;ble_ota_security_status_t sec;
    if(s_management==MGMT_STOP_PENDING && (e=stop_management())!=ESP_OK) goto done;
    if(s_management==MGMT_OPEN)goto done;
    if(svc_apps_owns_ble()) {
        if(!s_close_failed && !atomic_load(&s_expired)) goto done;
        e=close_receiver();
        if(e!=ESP_OK) goto done;
    }
    ble_ota_security_status_get(&sec);
    if(!sec.bonded||svc_apps_status_get(&apps)!=ESP_OK||!apps.ready||ble_ota_is_enabled()){e=ESP_ERR_INVALID_STATE;goto done;}
    const ble_ota_sink_t *sinks[BLE_OTA_TARGET_COUNT]={[BLE_OTA_TARGET_PACKAGE]=svc_apps_sink()};
    e=svc_transfer_open(sinks);
    if(e==ESP_OK){portENTER_CRITICAL(&s_receive_lock);s_management=MGMT_OPEN;portEXIT_CRITICAL(&s_receive_lock);}
done:control_end();return e;
}
esp_err_t svc_apps_management_close(void) {
    if(!control_begin())return ESP_ERR_INVALID_STATE;
    esp_err_t e=ESP_OK;
    if(s_management==MGMT_OPEN&&svc_apps_owns_ble()) {
        portENTER_CRITICAL(&s_receive_lock);s_management=MGMT_CLOSED;portEXIT_CRITICAL(&s_receive_lock);
    } else if(s_management!=MGMT_CLOSED) e=stop_management();
    control_end();return e;
}
esp_err_t svc_apps_receive_grant_remote(void) {
    if(!control_begin())return ESP_ERR_INVALID_STATE;
    esp_err_t e=ESP_ERR_INVALID_STATE;
    portENTER_CRITICAL(&s_receive_lock);
    if(!s_close_failed && ((s_management==MGMT_OPEN&&!s_receive.listening) || (s_remote_only&&s_receive.listening&&s_receive.state!=SVC_APPS_RECEIVE_DATA&&s_receive.state!=SVC_APPS_RECEIVE_VERIFYING))){
        memset(&s_receive,0,sizeof(s_receive));s_expired=false;s_remote_only=true;s_receive.listening=true;s_receive.state=SVC_APPS_RECEIVE_WAITING;e=ESP_OK;
    }
    portEXIT_CRITICAL(&s_receive_lock);control_end();return e;
}

bool svc_apps_receive_remote_only(void) {
    portENTER_CRITICAL(&s_receive_lock);bool remote=s_remote_only;portEXIT_CRITICAL(&s_receive_lock);return remote;
}
