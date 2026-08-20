/*
 * Keys -> app_events.
 *
 * Deliberately not a task and deliberately not under tasks/: the BSP already
 * runs the sampling task, so all this does is decide where its events go. Adding
 * a task here would mean a second thread doing nothing but forwarding.
 *
 * This is the whole of the app layer's key policy. The BSP decides what counts
 * as a press; this file decides what a press means to the rest of the system.
 */
#include "app_button.h"

#include "app_events.h"
#include "bsp_eebadge.h"
#include "esp_log.h"

static const char *TAG = "app_button";

/* Both thresholds live here, not in the BSP: they are feel decisions, not
   properties of the board.

   The double-click window is the one with a cost attached -- every single click
   is held back this long before it is reported, because until the window closes
   it might be the first half of a double. 300 ms is short enough that a tap still
   feels immediate and long enough for a deliberate double click to land. Set it
   to 0 to trade the gesture away and get short presses back on release. */
#define APP_BUTTON_LONG_PRESS_MS    (1000)
#define APP_BUTTON_DOUBLE_CLICK_MS  (300)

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
        /* The BSP never reports a long press or a double on this key. If one
           somehow arrives, treat it as a tap rather than dropping it: the user
           did press the key. */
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
        /* A board profile with no keys is a valid board, not a failure. */
        ESP_LOGI(TAG, "no keys on this board");
        return ESP_OK;
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "button init failed: %s", esp_err_to_name(err));
    }
    return err;
}
