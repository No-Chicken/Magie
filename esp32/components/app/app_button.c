/*
 * 按键 -> app_bridge。
 *
 * 刻意不做成任务，也刻意不放在 tasks/ 下：采样任务已经由 BSP 在跑，这里做的全部事情
 * 就是决定它的事件往哪走。在这里再起一个任务，等于多一个只负责转发的线程。
 *
 * 这就是 app 层按键策略的全部。BSP 决定什么算一次按压；这个文件决定一次按压对系统
 * 其余部分意味着什么。
 */
#include "app_button.h"

#include "app_bridge.h"
#include "bsp_button.h"
#include "esp_log.h"
#include "svc_apps.h"

static const char *TAG = "app_button";

static void on_button(bsp_button_id_t id, bsp_button_event_t event,
                      void *user_data)
{
    (void)user_data;

    app_event_id_t evt;
    switch (id) {
    case BSP_BUTTON_USER:
        switch (event) {
        case BSP_BUTTON_EVENT_DOUBLE_PRESS: evt = APP_EVT_BUTTON_DOUBLE; break;
        case BSP_BUTTON_EVENT_LONG_PRESS:   evt = APP_EVT_BUTTON_LONG;   break;
        case BSP_BUTTON_EVENT_SHORT_PRESS:  evt = APP_EVT_BUTTON_SHORT;  break;
        default:
            ESP_LOGW(TAG, "unknown event %d on user key", (int)event);
            return;
        }
        break;
    case BSP_BUTTON_POWER:
        if (event != BSP_BUTTON_EVENT_POWER_DOWN && event != BSP_BUTTON_EVENT_POWER_UP) return;
        svc_apps_power_key(event == BSP_BUTTON_EVENT_POWER_DOWN);
        if (event == BSP_BUTTON_EVENT_POWER_DOWN) return;
        evt = APP_EVT_BUTTON_POWER;
        break;
    default:
        ESP_LOGW(TAG, "event %d from unknown key %d", (int)event, (int)id);
        return;
    }

    esp_err_t err = app_event_post(evt, NULL, 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "post failed: %s", esp_err_to_name(err));
    }
}

esp_err_t app_button_start(void)
{
    esp_err_t err = bsp_button_init(on_button, APP_BUTTON_LONG_PRESS_MS,
                                    APP_BUTTON_DOUBLE_CLICK_MS, NULL);
    if (err == ESP_ERR_NOT_SUPPORTED) {
        /* 没有按键的板型是合法的板子，不是失败。 */
        ESP_LOGI(TAG, "no keys on this board");
        return ESP_OK;
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "button init failed: %s", esp_err_to_name(err));
    }
    return err;
}
