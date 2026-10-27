#include "app_debug.h"

#if CONFIG_EEBADGE_EEDB
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

#define HOST_ACTIVE_US 3000000

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static app_debug_touch_t s_queue[APP_DEBUG_TOUCH_QUEUE];
static unsigned s_read, s_count;
static const app_debug_ui_t *s_ui;
static volatile int64_t s_host_seen_us;

esp_err_t app_debug_touch_push(const app_debug_touch_t *point)
{
    esp_err_t err = ESP_OK;
    portENTER_CRITICAL(&s_lock);
    if (s_count == APP_DEBUG_TOUCH_QUEUE) err = ESP_ERR_NO_MEM;
    else s_queue[(s_read + s_count++) % APP_DEBUG_TOUCH_QUEUE] = *point;
    portEXIT_CRITICAL(&s_lock);
    return err;
}

bool app_debug_touch_pop(app_debug_touch_t *out)
{
    bool available;
    portENTER_CRITICAL(&s_lock);
    available = s_count != 0;
    if (available) {
        *out = s_queue[s_read];
        s_read = (s_read + 1) % APP_DEBUG_TOUCH_QUEUE;
        s_count--;
    }
    portEXIT_CRITICAL(&s_lock);
    return available;
}

void app_debug_touch_clear(void)
{
    portENTER_CRITICAL(&s_lock);
    s_read = s_count = 0;
    portEXIT_CRITICAL(&s_lock);
}

void app_debug_ui_register(const app_debug_ui_t *ops) { s_ui = ops; }
const app_debug_ui_t *app_debug_ui_get(void) { return s_ui; }

void app_debug_host_seen(void) { s_host_seen_us = esp_timer_get_time(); }
bool app_debug_host_active(void)
{
    int64_t seen = s_host_seen_us;
    return seen && esp_timer_get_time() - seen < HOST_ACTIVE_US;
}
#endif
