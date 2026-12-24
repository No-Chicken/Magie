#include "svc_power.h"
#include "bsp_power.h"
#include "app_bridge.h"
#include "esp_timer.h"
#include "esp_log.h"
#include <stdatomic.h>
#include <inttypes.h>

static const char *TAG = "svc_power_mode";
static atomic_bool s_low_power;
static bool s_ready;

esp_err_t svc_power_management_init(void)
{
    if (s_ready) return ESP_OK;
    esp_err_t err = bsp_power_management_init();
    s_ready = err == ESP_OK;
    return err;
}

bool svc_power_low_power_get(void) { return atomic_load(&s_low_power); }

esp_err_t svc_power_low_power_set(bool enabled)
{
    if (enabled == atomic_load(&s_low_power)) return ESP_OK;
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    int64_t started = esp_timer_get_time();
    esp_err_t err = bsp_power_low_power_set(enabled);
    if (err != ESP_OK) return err;
    atomic_store(&s_low_power, enabled);
    /* 事件只是叫醒采集任务；状态以原子快照为准，丢事件仍有超时兜底。 */
    if (app_event_post(APP_EVT_POWER_MODE_CHANGED, NULL, 0) != ESP_OK)
        ESP_LOGW(TAG, "motion wake event dropped; worker will retry on timeout");
    ESP_LOGI(TAG, "low power %s, synchronous transition=%" PRId64 " us",
             enabled ? "entered" : "exited", esp_timer_get_time() - started);
    return ESP_OK;
}

void svc_power_sleep_ready_set(bool ready)
{
    bsp_power_sleep_ready_set(ready && svc_power_low_power_get());
}

void svc_power_screen_off_set(bool off)
{
    bsp_power_screen_off_set(off);
}

void svc_power_wake(void)
{
    bsp_power_wake();
}

bool svc_power_touch_wake_take(void)
{
    return bsp_power_touch_wake_take();
}
