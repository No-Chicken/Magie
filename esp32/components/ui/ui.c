#include "ui.h"
#include "common/lv_lib_pm.h"
#include "common/lv_i18n.h"
#include "common/app_registry.h"
#include "pages/ui_page_startup.h"
#include "pages/ui_page_main.h"
#include "pages/ui_page_settings.h"
#include "pages/ui_page_launcher.h"
#include "apps/wallpaper/wallpaper_app.h"
#include "apps/weather/weather_app.h"
#include "apps/pomodoro/pomodoro_app.h"
#include "apps/codex_usage/codex_usage_app.h"

#include "app_events.h"
#include "bsp_eebadge.h"
#include "lvgl.h"

/* Channel 1: drain the business->UI data queue. This timer callback runs in
   the LVGL task, so updating widgets here needs no display lock. */
static void ui_poll_timer(lv_timer_t *t)
{
    (void)t;
    app_ui_msg_t msg;
    while (app_ui_receive(&msg, 0) == ESP_OK) {
        if (app_registry_route_state(&msg)) {
            continue;
        }
        if (msg.type == APP_UI_STATE_DEMO_COUNTER) {
            ui_page_main_set_counter(msg.payload.demo_counter.counter);
        }
    }
}

/* Channel 2: language-change broadcast. This handler runs in the esp_event
   loop task (NOT the LVGL task), so we MUST hold the display lock while we
   touch LVGL widgets. */
static void on_lang_changed_evt(void *arg, esp_event_base_t base,
                                int32_t id, void *data)
{
    (void)arg; (void)base; (void)id; (void)data;
    bsp_display_lock(0xFFFFFFFF);        /* wait forever */
    lv_lib_pm_notify_lang_changed();
    bsp_display_unlock();
}

void ui_init(void)
{
    lv_i18n_init(LV_I18N_LANG_EN);

    lv_lib_pm_init();
    app_registry_init();
    lv_lib_pm_register(&ui_page_startup);
    lv_lib_pm_register(&ui_page_launcher);
    lv_lib_pm_register(&ui_page_main);
    lv_lib_pm_register(&ui_page_settings);
    app_registry_register(&weather_app);
    lv_lib_pm_register(weather_app.page);
    app_registry_register(&wallpaper_app);
    lv_lib_pm_register(wallpaper_app.page);
    app_registry_register(&pomodoro_app);
    lv_lib_pm_register(pomodoro_app.page);
    app_registry_register(&codex_usage_app);
    lv_lib_pm_register(codex_usage_app.page);

    lv_timer_create(ui_poll_timer, 20, NULL);

    app_event_handler_register(APP_EVT_LANG_CHANGED, on_lang_changed_evt, NULL);

    lv_lib_pm_goto("startup");
}
