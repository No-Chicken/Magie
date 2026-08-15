#include "ui.h"
#include "common/lv_lib_pm.h"
#include "common/lv_i18n.h"
#include "common/ui_notify.h"
#include "common/app_registry.h"
#include "common/ui_page_lifecycle.h"
#include "pages/ui_page_startup.h"
#include "pages/ui_global_settings_sheet.h"
#include "pages/ui_wallpaper_rebind_modal.h"
#include "pages/ui_page_settings.h"
#include "pages/ui_page_launcher.h"
#include "apps/wallpaper/wallpaper_app.h"
#include "apps/wallpaper/wallpaper_controller.h"
#include "apps/wallpaper/wallpaper_root.h"
#include "apps/weather/weather_app.h"
#include "apps/pomodoro/pomodoro_app.h"
#include "apps/codex_usage/codex_usage_app.h"

#include "app_events.h"
#include "bsp_eebadge.h"
#include "lvgl.h"

static void global_settings_obscured_changed(
    bool obscured, void *context)
{
    (void)context;
    wallpaper_root_set_settings_obscured(obscured);
    wallpaper_controller_set_settings_obscured(obscured);
}

static const ui_global_settings_sheet_callbacks_t
    s_global_settings_callbacks = {
        .obscured_changed = global_settings_obscured_changed,
        .context = NULL,
    };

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
            &s_global_settings_callbacks);
    }
}

/* Channel 1: drain the business->UI data queue. This timer callback runs in
   the LVGL task, so updating widgets here needs no display lock. */
static void ui_poll_timer(lv_timer_t *t)
{
    (void)t;
    ensure_global_settings();
    app_ui_msg_t msg;
    while (app_ui_receive(&msg, 0) == ESP_OK) {
        if (msg.type == APP_UI_STATE_BATTERY) {
            ui_global_settings_sheet_set_battery(
                msg.payload.battery.percent);
            continue;
        }
        if (msg.type == APP_UI_STATE_WALLPAPER) {
            if (!app_registry_route_state(&msg)) {
                wallpaper_app_state(&msg);
            }
            ui_wallpaper_rebind_modal_state(&msg);
            wallpaper_root_set_rebind_visible(
                ui_wallpaper_rebind_modal_visible());
            continue;
        }
        (void)app_registry_route_state(&msg);
    }
}

static const ui_page_lifecycle_resident_t s_wallpaper_lifecycle = {
    .page_name = "wallpaper",
    .will_leave = wallpaper_root_will_leave,
    .did_enter = wallpaper_root_did_enter,
};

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
    default:
        return;              /* 没有页面关心的事件，直接忽略 */
    }

    bsp_display_lock(0xFFFFFFFF);        /* 不在 LVGL 任务，必须加锁 */
    lv_lib_pm_notify(notify_id, data);
    bsp_display_unlock();
}

void ui_init(void)
{
    lv_i18n_init(LV_I18N_LANG_EN);

    lv_lib_pm_init();
    app_registry_init();
    lv_lib_pm_register(&ui_page_startup);
    lv_lib_pm_register(&wallpaper_root_page);
    ESP_ERROR_CHECK(lv_lib_pm_set_resident_root(
        "wallpaper", wallpaper_root_did_hide));
    lv_lib_pm_register(&ui_page_launcher);
    lv_lib_pm_register(&ui_page_settings);
    app_registry_register(&weather_app);
    lv_lib_pm_register(weather_app.page);
    app_registry_register(&wallpaper_app);
    lv_lib_pm_register(wallpaper_app.page);
    app_registry_register(&pomodoro_app);
    lv_lib_pm_register(pomodoro_app.page);
    app_registry_register(&codex_usage_app);
    lv_lib_pm_register(codex_usage_app.page);
    ui_page_lifecycle_install(&s_wallpaper_lifecycle);
    ui_page_lifecycle_install_global(&s_global_page_lifecycle);
    ensure_global_settings();

    lv_timer_create(ui_poll_timer, 20, NULL);

    /* 注册 ANY_ID，由 on_app_event 里的 switch 决定哪些要转给页面。这样以后
       新增事件只改那个 switch，不用再加一次注册。 */
    app_event_handler_register(ESP_EVENT_ANY_ID, on_app_event, NULL);

    lv_lib_pm_goto("startup");
}
