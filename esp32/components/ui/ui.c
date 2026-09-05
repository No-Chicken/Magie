#include "ui.h"
#include "common/lv_lib_pm.h"
#include "common/lv_i18n.h"
#include "common/ui_language.h"
#include "common/ui_notify.h"
#include "ui_input.h"
#include "common/ui_asset_picker.h"
#include "pages/system/ui_page_startup.h"
#include "pages/home/ui_page_home.h"
#include "pages/home/ui_page_home_panel.h"
#include "pages/gif/ui_page_gif.h"
#include "pages/settings/ui_page_settings.h"
#include "pages/system/ui_page_shutdown.h"
#include "pages/system/ui_page_charge.h"
#include "pages/menu/ui_menu_host.h"
#include "pages/menu/views/ui_menu_apps.h"

#include "app_bridge.h"
#include "bsp_display.h"
#include "esp_log.h"
#include "lvgl.h"

#include <string.h>

static const char *TAG = "ui";


#define CHARGE_IDLE_RETURN_MS (15000)
static bool s_usb_present = false;

/* 通道 3：读最新的变量快照，喂给面板。 */
static void ui_poll_timer(lv_timer_t *t)
{
    (void)t;
    app_ui_msg_t message;
    while (app_ui_receive(&message, 0) == ESP_OK) ui_menu_apps_state(&message);
    app_battery_t batt;
    if (app_snapshot_battery_get(&batt) == ESP_OK) {
        ui_page_home_panel_set_battery(batt.percent);
        ui_page_charge_set_battery(batt.percent);
    }

    const char *curr = lv_lib_pm_current();
    bool on_charge = curr && strcmp(curr, "charge") == 0;
    if (s_usb_present && !on_charge && !ui_menu_host_busy() &&
        !ui_page_home_is_locked() && !ui_asset_picker_active()) {
        uint32_t idle_ms = lv_display_get_inactive_time(NULL);
        if (idle_ms >= CHARGE_IDLE_RETURN_MS) {
            if (curr && strcmp(curr, "startup") != 0) {
                ui_page_charge_enter(true);
            }
        }
    }
}

/* Channel 2: 广播事件 -> 当前页。这个 handler 跑在 event loop 任务里
   （不是 LVGL 任务），所以碰 LVGL 之前必须先取显示锁。
   app_event_id_t -> ui_notify_id_t 的映射只在这一处，页面因此不必知道
   通知是从 esp_event 来的。 */
static void on_app_event(void *arg, esp_event_base_t base,
                         int32_t id, void *data)
{
    (void)arg; (void)base;

    int notify_id;
    switch ((app_event_id_t)id) {
    case APP_EVT_LANG_CHANGED:
        notify_id = UI_NOTIFY_LANG_CHANGED;
        break;
    case APP_EVT_SETTINGS_CHANGED:
        notify_id = UI_NOTIFY_SETTINGS_CHANGED;
        break;
    case APP_EVT_ASSETS_CHANGED:
        notify_id = UI_NOTIFY_ASSETS_CHANGED;
        break;
    case APP_EVT_BUTTON_SHORT:
        ESP_LOGI(TAG, "button: short press");
        bsp_display_lock(0xFFFFFFFF);
        ui_input_key(UI_NOTIFY_KEY_SHORT);
        bsp_display_unlock();
        return;
    case APP_EVT_BUTTON_DOUBLE:
        ESP_LOGI(TAG, "button: double press");
        bsp_display_lock(0xFFFFFFFF);
        ui_input_key(UI_NOTIFY_KEY_DOUBLE);
        bsp_display_unlock();
        return;
    case APP_EVT_BUTTON_LONG:
        ESP_LOGI(TAG, "button: long press");
        bsp_display_lock(0xFFFFFFFF);
        ui_input_key(UI_NOTIFY_KEY_LONG);
        bsp_display_unlock();
        return;
    case APP_EVT_BUTTON_POWER:
        ESP_LOGI(TAG, "button: power key tapped");
        bsp_display_lock(0xFFFFFFFF);
        lv_display_trigger_activity(NULL);
        bsp_display_unlock();
        return;
    case APP_EVT_SHAKE:
        ESP_LOGI(TAG, "shake detected");
        return;
    case APP_EVT_LOW_BATTERY:
        ESP_LOGW(TAG, "battery low");
        return;
    case APP_EVT_CHARGING_CHANGED: {
        const app_charging_t *chg = (const app_charging_t *)data;
        if (chg) {
            ESP_LOGI(TAG, "charger %s, %s", chg->usb_present ? "in" : "out",
                     chg->charging ? "charging" : "not charging");
            bsp_display_lock(0xFFFFFFFF);    /* 不在 LVGL 任务，必须加锁 */
            ui_page_home_panel_set_charging(chg->charging);
            ui_page_charge_set_charging(chg->charging);

            const char *curr = lv_lib_pm_current();
            bool on_charge = curr && strcmp(curr, "charge") == 0;
            bool rising_edge  = chg->usb_present && !s_usb_present;
            bool falling_edge = !chg->usb_present && s_usb_present;

            if (rising_edge && !on_charge && !ui_page_home_is_locked() &&
                !ui_asset_picker_active() && !ui_menu_host_busy()) {
                /* 开机页还在跑启动动画时不抢它，否则动画的 goto("home") 会
                   紧跟着把充电页顶掉，看起来像闪了一下。 */
                if (curr && strcmp(curr, "startup") != 0) {
                    ui_page_charge_enter(false);
                }
            } else if (falling_edge && on_charge) {
                ui_page_charge_back(LV_LIB_PM_DIR_AUTO);
            }

            s_usb_present = chg->usb_present;
            bsp_display_unlock();
        }
        return;
    }
    default:
        return;
    }

    bsp_display_lock(0xFFFFFFFF);        /* 不在 LVGL 任务，必须加锁 */
    lv_lib_pm_notify(notify_id, data);
    bsp_display_unlock();
}

void ui_init(void)
{
    ui_language_init();

    lv_lib_pm_init();
    lv_lib_pm_register(&ui_page_startup);
    lv_lib_pm_register(&ui_page_home);
    lv_lib_pm_register(&ui_page_gif);
    lv_lib_pm_register(&ui_page_settings);
    lv_lib_pm_register(&ui_page_shutdown);
    lv_lib_pm_register(&ui_page_charge);

    lv_timer_create(ui_poll_timer, 50, NULL);

    /* 注册 ANY_ID，由 on_app_event 里的 switch 决定哪些要转给页面。这样以后
       新增事件只改那个 switch，不用再加一次注册。 */
    app_event_handler_register(ESP_EVENT_ANY_ID, on_app_event, NULL);

    lv_lib_pm_goto("startup");
}
