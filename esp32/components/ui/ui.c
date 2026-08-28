#include "ui.h"
#include "common/lv_lib_pm.h"
#include "common/lv_i18n.h"
#include "common/ui_notify.h"
#include "common/app_registry.h"
#include "common/ui_page_lifecycle.h"
#include "pages/ui_page_startup.h"
#include "pages/ui_global_settings_sheet.h"
#include "pages/ui_global_settings_bridge.h"
#include "pages/ui_wallpaper_rebind_modal.h"
#include "pages/ui_page_launcher.h"
#include "apps/wallpaper/wallpaper_app.h"
#include "apps/wallpaper/wallpaper_controller.h"
#include "apps/wallpaper/wallpaper_navigation_session_closer.h"
#include "apps/weather/weather_app.h"
#include "apps/pomodoro/pomodoro_app.h"
#include "apps/codex_usage/codex_usage_app.h"

#include "app_bridge.h"
#include "bsp_eebadge.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lvgl.h"

static void global_settings_page_will_leave(
    const char *page_name, void *context)
{
    (void)page_name;
    (void)context;
    ui_global_settings_sheet_close();
}

static const ui_page_lifecycle_global_t s_global_page_lifecycle = {
    .will_leave = global_settings_page_will_leave,
    .did_enter = NULL,
    .context = NULL,
};

static void ensure_global_settings(void)
{
    if (ui_global_settings_sheet_sensor() == NULL) {
        (void)ui_global_settings_sheet_init(
            ui_global_settings_bridge_callbacks());
    }
}

/* Channel 1: drain the business->UI data queue. This timer callback runs in
   the LVGL task, so updating widgets here needs no display lock. */
static void ui_poll_timer(lv_timer_t *timer)
{
    (void)timer;
    ensure_global_settings();
    app_ui_msg_t message;
    while (app_ui_receive(&message, 0U) == ESP_OK) {
        if (message.type == APP_UI_STATE_BATTERY) {
            ui_global_settings_sheet_set_battery(
                message.payload.battery.percent);
            continue;
        }
        (void)app_registry_route_state(&message);
        if (message.type == APP_UI_STATE_WALLPAPER) {
            ui_wallpaper_rebind_modal_state(&message);
        }
    }
    app_battery_t battery;
    if (app_snapshot_battery_get(&battery) == ESP_OK) {
        ui_global_settings_sheet_set_battery(battery.percent);
    }
    const uint64_t now_ms =
        (uint64_t)esp_timer_get_time() / 1000U;
    wallpaper_navigation_session_closer_tick(now_ms);
    wallpaper_controller_navigation_tick(now_ms);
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
    case APP_EVT_BUTTON_SHORT:
        ESP_LOGI("ui", "button: short press");
        return;
    case APP_EVT_BUTTON_DOUBLE:
        ESP_LOGI("ui", "button: double press");
        return;
    case APP_EVT_BUTTON_LONG:
        ESP_LOGI("ui", "button: long press");
        return;
    case APP_EVT_BUTTON_POWER:
        ESP_LOGI("ui", "button: power key tapped");
        return;
    case APP_EVT_SHAKE:
        ESP_LOGI("ui", "shake detected");
        return;
    case APP_EVT_LOW_BATTERY:
        ESP_LOGW("ui", "battery low");
        return;
    case APP_EVT_CHARGING_CHANGED: {
        const app_charging_t *charging = data;
        if (charging != NULL) {
            ESP_LOGI("ui", "charger %s, %s",
                     charging->usb_present ? "in" : "out",
                     charging->charging ? "charging" : "not charging");
        }
        return;
    }
    default:
        return;              /* 没有页面关心的事件，直接忽略 */
    }

    bsp_display_lock(0xFFFFFFFF);        /* 不在 LVGL 任务，必须加锁 */
    lv_lib_pm_notify(notify_id, data);
    bsp_display_unlock();
}

void ui_init(void)
{
    wallpaper_navigation_session_closer_init();
    lv_i18n_init(LV_I18N_LANG_EN);

    lv_lib_pm_init();
    app_registry_init();
    lv_lib_pm_register(&ui_page_startup);
    lv_lib_pm_register(&ui_page_launcher);
    ESP_ERROR_CHECK(lv_lib_pm_set_resident_root("launcher", NULL));
    app_registry_register(&weather_app);
    lv_lib_pm_register(weather_app.page);
    app_registry_register(&wallpaper_app);
    lv_lib_pm_register(wallpaper_app.page);
    app_registry_register(&pomodoro_app);
    lv_lib_pm_register(pomodoro_app.page);
    app_registry_register(&codex_usage_app);
    lv_lib_pm_register(codex_usage_app.page);
    ui_page_lifecycle_install(NULL);
    ui_page_lifecycle_install_global(&s_global_page_lifecycle);
    ensure_global_settings();

    lv_timer_create(ui_poll_timer, 20, NULL);

    /* 注册 ANY_ID，由 on_app_event 里的 switch 决定哪些要转给页面。这样以后
       新增事件只改那个 switch，不用再加一次注册。 */
    app_event_handler_register(ESP_EVENT_ANY_ID, on_app_event, NULL);

    lv_lib_pm_goto("startup");
}
