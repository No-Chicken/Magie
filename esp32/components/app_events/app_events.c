#include "app_events.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "esp_log.h"

ESP_EVENT_DEFINE_BASE(APP_EVENTS);

static const char *TAG = "app_events";

#define APP_UI_QUEUE_LEN 16

static QueueHandle_t s_ui_queue = NULL;
static bool s_initialized = false;

esp_err_t app_events_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

    s_ui_queue = xQueueCreate(APP_UI_QUEUE_LEN, sizeof(app_ui_msg_t));
    if (!s_ui_queue) {
        ESP_LOGE(TAG, "failed to create UI queue");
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
