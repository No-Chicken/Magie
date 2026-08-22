#include "app_bridge.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_log.h"

ESP_EVENT_DEFINE_BASE(APP_EVENTS);

static const char *TAG = "app_bridge";

#define APP_UI_QUEUE_LEN 16

static QueueHandle_t s_ui_queue = NULL;
static bool s_initialized = false;

/* Channel 3. Everything the snapshot lock protects lives inside this struct, and
   nothing outside it does -- containment says what a comment would otherwise have
   to be trusted to say.

   One lock for all snapshots: they are published from different tasks but each is
   only ever held for a struct copy, so contention is immeasurable and two locks
   would only be two things to get wrong. */
static struct {
    SemaphoreHandle_t lock;
    app_motion_t      motion;
    bool              motion_valid;
    app_battery_t     battery;
    bool              battery_valid;
} s_snap;

#define SNAP_LOCK_TIMEOUT_MS 2

static bool snap_lock(void)
{
    if (xSemaphoreTake(s_snap.lock, pdMS_TO_TICKS(SNAP_LOCK_TIMEOUT_MS)) == pdTRUE) {
        return true;
    }

    static bool warned = false;
    if (!warned) {
        warned = true;
        ESP_LOGW(TAG, "snapshot lock held >%d ms -- a blocking call got inside it?",
                 SNAP_LOCK_TIMEOUT_MS);
    }
    return false;
}

esp_err_t app_bridge_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

    s_ui_queue = xQueueCreate(APP_UI_QUEUE_LEN, sizeof(app_ui_msg_t));
    if (!s_ui_queue) {
        ESP_LOGE(TAG, "failed to create UI queue");
        return ESP_ERR_NO_MEM;
    }

    s_snap.lock = xSemaphoreCreateMutex();
    if (!s_snap.lock) {
        vQueueDelete(s_ui_queue);
        s_ui_queue = NULL;
        ESP_LOGE(TAG, "failed to create snapshot lock");
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        /* INVALID_STATE just means the default loop already exists. */
        ESP_LOGE(TAG, "event loop create failed: %s", esp_err_to_name(err));
        return err;
    }

    s_initialized = true;
    return ESP_OK;
}

esp_err_t app_ui_post(const app_ui_msg_t *msg)
{
    if (!s_ui_queue || !msg) {
        return ESP_ERR_INVALID_STATE;
    }
    return xQueueSend(s_ui_queue, msg, 0) == pdTRUE ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t app_ui_receive(app_ui_msg_t *msg, uint32_t ticks_to_wait)
{
    if (!s_ui_queue || !msg) {
        return ESP_ERR_INVALID_STATE;
    }
    return xQueueReceive(s_ui_queue, msg, ticks_to_wait) == pdTRUE
               ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t app_event_post(app_event_id_t id, const void *data, size_t data_size)
{
    return esp_event_post(APP_EVENTS, id, (void *)data, data_size, 0);
}

esp_err_t app_event_handler_register(app_event_id_t id,
                                     esp_event_handler_t handler, void *arg)
{
    return esp_event_handler_register(APP_EVENTS, id, handler, arg);
}

esp_err_t app_snapshot_motion_publish(const app_motion_t *sample)
{
    if (!s_snap.lock || !sample) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!snap_lock()) {
        return ESP_ERR_TIMEOUT;
    }
    s_snap.motion       = *sample;
    s_snap.motion_valid = true;
    xSemaphoreGive(s_snap.lock);
    return ESP_OK;
}

esp_err_t app_snapshot_motion_get(app_motion_t *out)
{
    if (!s_snap.lock || !out) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!snap_lock()) {
        return ESP_ERR_TIMEOUT;
    }
    bool valid = s_snap.motion_valid;
    if (valid) {
        *out = s_snap.motion;
    }
    xSemaphoreGive(s_snap.lock);
    return valid ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t app_snapshot_battery_publish(const app_battery_t *sample)
{
    if (!s_snap.lock || !sample) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!snap_lock()) {
        return ESP_ERR_TIMEOUT;
    }
    s_snap.battery       = *sample;
    s_snap.battery_valid = true;
    xSemaphoreGive(s_snap.lock);
    return ESP_OK;
}

esp_err_t app_snapshot_battery_get(app_battery_t *out)
{
    if (!s_snap.lock || !out) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!snap_lock()) {
        return ESP_ERR_TIMEOUT;
    }
    bool valid = s_snap.battery_valid;
    if (valid) {
        *out = s_snap.battery;
    }
    xSemaphoreGive(s_snap.lock);
    return valid ? ESP_OK : ESP_ERR_NOT_FOUND;
}
