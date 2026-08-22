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

/* Channel 3. One lock for both snapshots: they are published from different tasks
   but each is only ever held for a struct copy, so contention is immeasurable and
   two locks would only be two things to get wrong.

   The motion struct is 28 bytes, so without a lock a reader could see half of one
   sample and half of the next -- an accel vector that never existed, which for a
   tilt-controlled game would read as a jerk. */
static SemaphoreHandle_t s_snapshot_lock = NULL;
static app_motion_t      s_motion;
static bool              s_motion_valid = false;
static app_battery_t     s_battery;
static bool              s_battery_valid = false;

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

    s_snapshot_lock = xSemaphoreCreateMutex();
    if (!s_snapshot_lock) {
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
    if (!s_snapshot_lock || !sample) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(s_snapshot_lock, portMAX_DELAY);
    s_motion       = *sample;
    s_motion_valid = true;
    xSemaphoreGive(s_snapshot_lock);
    return ESP_OK;
}

esp_err_t app_snapshot_motion_get(app_motion_t *out)
{
    if (!s_snapshot_lock || !out) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(s_snapshot_lock, portMAX_DELAY);
    bool valid = s_motion_valid;
    if (valid) {
        *out = s_motion;
    }
    xSemaphoreGive(s_snapshot_lock);
    return valid ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t app_snapshot_battery_publish(const app_battery_t *sample)
{
    if (!s_snapshot_lock || !sample) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(s_snapshot_lock, portMAX_DELAY);
    s_battery       = *sample;
    s_battery_valid = true;
    xSemaphoreGive(s_snapshot_lock);
    return ESP_OK;
}

esp_err_t app_snapshot_battery_get(app_battery_t *out)
{
    if (!s_snapshot_lock || !out) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(s_snapshot_lock, portMAX_DELAY);
    bool valid = s_battery_valid;
    if (valid) {
        *out = s_battery;
    }
    xSemaphoreGive(s_snapshot_lock);
    return valid ? ESP_OK : ESP_ERR_NOT_FOUND;
}
