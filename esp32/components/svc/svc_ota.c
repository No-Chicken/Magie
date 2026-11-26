#include "svc_ota.h"
#include "svc_ota_transport.h"
#include "svc_wifi.h"
#include "svc_transfer_internal.h"
#include "svc_assets_internal.h"
#include "svc_apps_internal.h"
#include "svc_apps.h"
#include "ble_ota.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "esp_crc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <inttypes.h>
#include <string.h>

static const char *TAG = "svc_ota";
/* 快照锁只保护状态，操作锁独占 Flash 调用，生命周期锁串行本地启停。
 * 回调不取生命周期锁；stop 等待回调时不会形成反向锁依赖。 */
static SemaphoreHandle_t s_lock, s_operation, s_lifecycle;
static bool s_ready, s_accepting, s_active, s_connected;
static bool s_firmware;
static esp_err_t s_wifi_start_error;
static svc_transfer_channel_t s_transport;
static svc_ota_state_t s_state = SVC_OTA_STATE_IDLE;
static uint32_t s_received, s_total, s_session, s_ble_session;
static int64_t s_started_us;
static esp_err_t s_err;
static esp_ota_handle_t s_handle;
static const esp_partition_t *s_target;
static uint32_t s_last_offset, s_last_length, s_last_crc;

/* svc_init 在开机阶段串行调用 mark_valid，初始化完成后才开放 UI。 */
static bool ensure_ready(void)
{
    if (!s_ready) {
        if (!s_lock) s_lock = xSemaphoreCreateMutex();
        if (!s_operation) s_operation = xSemaphoreCreateMutex();
        if (!s_lifecycle) s_lifecycle = xSemaphoreCreateMutex();
        if (!s_lock || !s_operation || !s_lifecycle) return false;
        s_ready = true;
    }
    return true;
}

static void state_set(svc_ota_state_t state, esp_err_t err)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_state = state; s_err = err;
    xSemaphoreGive(s_lock);
}

/* 只在操作锁内调用，Flash 操作不占用快照锁。 */
static void handle_discard(void)
{
    if (s_handle) esp_ota_abort(s_handle);
    s_handle = 0; s_target = NULL;
}

static bool owns_session(svc_transfer_channel_t channel, uint32_t session)
{ return s_accepting && channel == s_transport && session && session == s_session; }

esp_err_t svc_ota_session_begin(svc_transfer_channel_t channel, uint32_t total, uint32_t *session)
{
    if (!session || !svc_transfer_channel_valid(channel)) return ESP_ERR_INVALID_ARG;
    *session = 0;
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_operation, portMAX_DELAY);
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (!s_accepting || s_handle || s_state == SVC_OTA_STATE_SUCCESS) goto done;
    if (!total && channel != SVC_TRANSFER_BLE) {err = ESP_ERR_INVALID_SIZE; goto done;}
    const esp_partition_t *target = esp_ota_get_next_update_partition(NULL);
    if (!target || target == esp_ota_get_running_partition()) {err = ESP_ERR_NOT_FOUND; goto done;}
    if (total > target->size) {err = ESP_ERR_INVALID_SIZE; goto done;}
    svc_apps_stop(0);
    uint32_t next;
    do {next = esp_random();} while (!next || next == s_session);
    s_session = next; s_last_length = 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_transport=channel;
    s_started_us = esp_timer_get_time(); s_received = 0; s_total = total;
    s_state = SVC_OTA_STATE_RECEIVING; s_err = ESP_OK;
    xSemaphoreGive(s_lock);
    err = esp_ota_begin(target, total ? total : OTA_WITH_SEQUENTIAL_WRITES, &s_handle);
    if (err != ESP_OK) {s_handle = 0; state_set(SVC_OTA_STATE_FAILED, err); goto done;}
    s_target = target; *session = s_session;
    ESP_LOGI(TAG, "channel=%d session=%" PRIu32 " writing '%s', %" PRIu32 " bytes",
             channel, s_session, target->label, total);
done:
    xSemaphoreGive(s_operation);
    return err;
}

esp_err_t svc_ota_session_write(svc_transfer_channel_t channel, uint32_t session,
                               uint32_t offset, const void *data, size_t length)
{
    if (!data || !length || length > SVC_OTA_BLOCK_MAX) return ESP_ERR_INVALID_ARG;
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_operation, portMAX_DELAY);
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (!owns_session(channel, session) || !s_handle) goto done;
    uint32_t crc = esp_crc32_le(0, data, (uint32_t)length);
    if (s_last_length && offset == s_last_offset) {
        err = length == s_last_length && crc == s_last_crc ? ESP_OK : ESP_ERR_INVALID_ARG;
        goto done;
    }
    if (offset != s_received) {err = ESP_ERR_INVALID_ARG; goto done;}
    uint32_t limit = s_total ? s_total : s_target->size;
    if (offset > limit || length > limit - offset) {err = ESP_ERR_INVALID_SIZE; goto done;}
    err = esp_ota_write(s_handle, data, length);
    if (err != ESP_OK) {handle_discard(); state_set(SVC_OTA_STATE_FAILED, err); goto done;}
    s_last_offset = offset; s_last_length = (uint32_t)length; s_last_crc = crc;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_received += (uint32_t)length;
    xSemaphoreGive(s_lock);
done:
    xSemaphoreGive(s_operation);
    return err;
}

esp_err_t svc_ota_session_finish(svc_transfer_channel_t channel, uint32_t session)
{
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_operation, portMAX_DELAY);
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (!owns_session(channel, session)) goto done;
    if (s_state == SVC_OTA_STATE_SUCCESS) {err = ESP_OK; goto done;}
    if (!s_handle || !s_target) goto done;
    if (!s_received || (s_total && s_received != s_total)) {err = ESP_ERR_INVALID_SIZE; handle_discard(); state_set(SVC_OTA_STATE_FAILED,err); goto done;}
    const esp_partition_t *target = s_target;
    esp_ota_handle_t handle = s_handle;
    s_handle = 0; s_target = NULL;
    /* end 消耗 handle 并校验签名，成功后才切换启动槽。 */
    err = esp_ota_end(handle);
    if (err == ESP_OK) err = esp_ota_set_boot_partition(target);
    state_set(err == ESP_OK ? SVC_OTA_STATE_SUCCESS : SVC_OTA_STATE_FAILED, err);
    if (err == ESP_OK) ESP_LOGI(TAG, "image verified, next boot -> '%s' (%" PRIu32 " bytes)", target->label, s_received);
    else ESP_LOGE(TAG, "image finish failed: %s", esp_err_to_name(err));
done:
    xSemaphoreGive(s_operation);
    return err;
}

esp_err_t svc_ota_session_abort(svc_transfer_channel_t channel, uint32_t session)
{
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_operation, portMAX_DELAY);
    /* stop 已撤销 accepting，当前所有者的清理回调仍然有效。 */
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (channel == s_transport && session && session == s_session) {
        handle_discard();
        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (s_state == SVC_OTA_STATE_RECEIVING) {
            s_state = s_accepting ? SVC_OTA_STATE_WAITING : SVC_OTA_STATE_IDLE;
            s_received = s_total = 0; s_err = ESP_OK;
        }
        xSemaphoreGive(s_lock);
        err = ESP_OK;
    }
    xSemaphoreGive(s_operation);
    return err;
}

esp_err_t svc_ota_session_fail(svc_transfer_channel_t channel, uint32_t session, esp_err_t error)
{
    if (error == ESP_OK) return ESP_ERR_INVALID_ARG;
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_operation, portMAX_DELAY);
    esp_err_t err = ESP_ERR_INVALID_STATE;
    /* 迟到错误不能覆盖新会话、成功镜像或本地停止状态。 */
    if (owns_session(channel, session) &&
        (s_state == SVC_OTA_STATE_RECEIVING || s_state == SVC_OTA_STATE_FAILED)) {
        handle_discard();
        /* 超时兜底不能覆盖已经记录的 Flash/验签失败原因。 */
        state_set(SVC_OTA_STATE_FAILED, s_state == SVC_OTA_STATE_FAILED && s_err != ESP_OK ? s_err : error);
        err = ESP_OK;
    }
    xSemaphoreGive(s_operation);
    return err;
}

void svc_ota_transport_connected(svc_transfer_channel_t channel, bool connected)
{
    if (!s_ready) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (channel == s_transport) s_connected = s_active && connected;
    xSemaphoreGive(s_lock);
}

static esp_err_t sink_begin(void *ctx, uint32_t total)
{ (void)ctx; return svc_ota_session_begin(svc_transfer_channel(), total, &s_ble_session); }
static esp_err_t sink_write(void *ctx, const void *data, size_t len)
{ (void)ctx; return svc_ota_session_write(svc_transfer_channel(), s_ble_session, s_received, data, len); }
static esp_err_t sink_finish(void *ctx)
{ (void)ctx; return svc_ota_session_finish(svc_transfer_channel(), s_ble_session); }
static void sink_abort(void *ctx)
{ (void)ctx; svc_ota_session_fail(svc_transfer_channel(), s_ble_session, ESP_ERR_TIMEOUT); }
static const ble_ota_sink_t s_sink = {.begin=sink_begin,.write=sink_write,.finish=sink_finish,.abort=sink_abort};

esp_err_t svc_ota_mark_valid(void)
{
    if (!ensure_ready()) return ESP_ERR_NO_MEM;
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (!running) return ESP_ERR_INVALID_STATE;
    esp_ota_img_states_t state;
    esp_err_t err = esp_ota_get_state_partition(running, &state);
    if (err != ESP_OK || state != ESP_OTA_IMG_PENDING_VERIFY) return ESP_OK;
    err = esp_ota_mark_app_valid_cancel_rollback();
    if (err == ESP_OK) ESP_LOGI(TAG, "first boot of '%s' confirmed, rollback cancelled", running->label);
    return err;
}

esp_err_t svc_ota_enable(bool firmware)
{
    if (svc_apps_owns_ble()) return ESP_ERR_INVALID_STATE;
    esp_err_t err = svc_apps_management_close();
    if (err != ESP_OK) return err;
    if (!ensure_ready()) return ESP_ERR_NO_MEM;
    svc_transfer_channel_t channel = SVC_TRANSFER_BLE;
    xSemaphoreTake(s_lifecycle, portMAX_DELAY);
    xSemaphoreTake(s_operation, portMAX_DELAY);
    if (s_active) {
        err = s_accepting && s_transport == channel ? ESP_OK : ESP_ERR_INVALID_STATE;
        xSemaphoreGive(s_operation); goto done;
    }
    s_firmware = firmware;
    s_wifi_start_error = ESP_OK;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_transport = channel; s_active = true; s_connected = false;
    s_state = SVC_OTA_STATE_WAITING; s_err = ESP_OK; s_received = s_total = 0; s_started_us = 0;
    xSemaphoreGive(s_lock);
    s_accepting = true; s_session = s_ble_session = 0;
    xSemaphoreGive(s_operation);
    const ble_ota_sink_t *sinks[BLE_OTA_TARGET_COUNT] = {0};
    if (firmware) sinks[BLE_OTA_TARGET_APP]=&s_sink;
    else sinks[BLE_OTA_TARGET_ASSET]=svc_assets_sink();
    err = !firmware && !sinks[BLE_OTA_TARGET_ASSET] ? ESP_ERR_NO_MEM : svc_transfer_open(sinks);
    if (err==ESP_OK) err=svc_ota_usb_start(firmware);
    if (err != ESP_OK) {
        xSemaphoreTake(s_operation, portMAX_DELAY);
        s_accepting = false;
        xSemaphoreGive(s_operation);
        state_set(SVC_OTA_STATE_FAILED, err);
        /* active 保留，disable 完成失败启动可能留下的资源清理。 */
    }
    ESP_LOGI(TAG, "OTA channel=%d open: %s", channel, esp_err_to_name(err));
done:
    xSemaphoreGive(s_lifecycle);
    return err;
}

esp_err_t svc_ota_request_wifi_offer(svc_ota_wifi_offer_t *out)
{
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    /* USB 解析器持接收锁；退出页面可能正持生命周期锁等待 USB，因此只试取。 */
    if (!xSemaphoreTake(s_lifecycle, 0)) return ESP_ERR_NOT_FINISHED;
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (!s_active || !s_accepting || !s_firmware) goto done;
    if (s_wifi_start_error != ESP_OK) {err = s_wifi_start_error; goto done;}
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool waiting = s_state == SVC_OTA_STATE_WAITING;
    xSemaphoreGive(s_lock);
    if (!waiting) goto done;
    if (svc_transfer_channel() != SVC_TRANSFER_WIFI) {
        if (!svc_wifi_configured()) {err = ESP_ERR_NOT_FOUND; goto done;}
        if (svc_transfer_close_idle() != ESP_OK) goto done;
        /* USB 保持开启用以轮询凭据；停 BLE 后才为 Wi-Fi 分配内存。 */
        err = ble_ota_stop();
        if (err == ESP_OK) err = svc_transfer_resume_wifi();
        if (err == ESP_OK) err = svc_ota_wifi_start();
        s_wifi_start_error = err;
        if (err != ESP_OK) goto done;
    }
    err = svc_ota_wifi_offer(out);
done:
    xSemaphoreGive(s_lifecycle);
    return err;
}

static esp_err_t disable(bool only_idle)
{
    if (svc_apps_owns_ble()) return ESP_OK;
    if (!ensure_ready()) return ESP_ERR_NO_MEM;
    xSemaphoreTake(s_lifecycle, portMAX_DELAY);
    if (only_idle && svc_transfer_close_idle() != ESP_OK) {
        xSemaphoreGive(s_lifecycle);
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(s_operation, portMAX_DELAY);
    s_accepting = false;
    xSemaphoreGive(s_operation);
    svc_ota_wifi_stop();
    esp_err_t err = svc_ota_usb_stop();
    if (err==ESP_OK) err=svc_transfer_close();
    xSemaphoreTake(s_operation, portMAX_DELAY);
    handle_discard();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (err == ESP_OK) {s_active = false; s_connected = false;}
    if (s_state != SVC_OTA_STATE_SUCCESS && s_state != SVC_OTA_STATE_FAILED) {
        s_state = SVC_OTA_STATE_IDLE; s_err = ESP_OK; s_received = s_total = 0;
    }
    xSemaphoreGive(s_lock);
    xSemaphoreGive(s_operation);
    xSemaphoreGive(s_lifecycle);
    return err;
}

esp_err_t svc_ota_disable(void) {return disable(false);}
esp_err_t svc_ota_close_idle(void) {return disable(true);}

esp_err_t svc_ota_status_get(svc_ota_status_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    if (!s_ready) return ESP_OK;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    out->state=s_state; out->started_us=s_started_us; out->received=s_received;
    out->total=s_total; out->err=s_err; out->transport=svc_transfer_channel(); out->connected=s_connected;
    bool active = s_active;
    xSemaphoreGive(s_lock);
    if (out->transport == SVC_TRANSFER_BLE && active) {
        out->connected = ble_ota_is_connected();
        ble_ota_security_status_t security;
        ble_ota_security_status_get(&security);
        out->connected=security.authenticated; out->bonded=security.bonded;
        out->pairing_open=security.pairing_open; out->passkey_visible=security.passkey_visible; out->passkey=security.passkey;
    }
    return ESP_OK;
}

esp_err_t svc_ota_reboot(void)
{
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool ok = s_state == SVC_OTA_STATE_SUCCESS;
    xSemaphoreGive(s_lock);
    if (!ok) return ESP_ERR_INVALID_STATE;
    ESP_LOGI(TAG, "rebooting into new firmware");
    vTaskDelay(pdMS_TO_TICKS(100)); esp_restart();
    return ESP_OK;
}
