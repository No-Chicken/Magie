/* 直接执行 ui.c 的生产事件/轮询函数，替代事件线程和板级显示锁。 */
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "lvgl.h"
#include "esp_log.h"
#include "../../components/app_bridge/include/app_bridge.h"
#include "svc_apps.h"
#include "svc_ota.h"
#include "svc_assets.h"
#include "svc_settings.h"
#include "lv_lib_pm.h"
#include "ui_notify.h"
#include "ui_input.h"
#include "ui_asset_picker.h"
#include "ui_apps_mobile_dialog.h"
#include "menu/views/ui_menu_views.h"
#include "home/ui_page_home.h"
#include "home/ui_page_home_panel.h"
#include "system/ui_page_charge.h"
#include "menu/ui_menu_host.h"
#include "apps/ui_page_apps.h"

static unsigned display_locks;
static esp_err_t bsp_display_lock(uint32_t timeout)
{ (void)timeout; ++display_locks; return ESP_OK; }
static void bsp_display_unlock(void)
{ if(!display_locks) abort(); --display_locks; }
esp_err_t app_snapshot_battery_get(app_battery_t *out)
{ *out = (app_battery_t){.percent=55}; return ESP_OK; }

#include "ui_events_under_test.h"

void test_dispatch_charger_pending(bool usb, bool charging)
{
    const char *before = lv_lib_pm_current();
    app_charging_t state = {.usb_present=usb, .charging=charging};
    on_app_event(NULL, NULL, APP_EVT_CHARGING_CHANGED, &state);
    if (display_locks) abort();
    if (before != lv_lib_pm_current()) {
        fprintf(stderr, "FAIL charger event rebuilt a page on the event task stack\n");
        exit(1);
    }
    /* esp_event 的 payload 返回后即失效，消费必须使用自己的副本。 */
    memset(&state, 0xA5, sizeof(state));
}
void test_dispatch_charger(bool usb, bool charging)
{
    test_dispatch_charger_pending(usb, charging);
    ui_poll_timer(NULL);
}
void test_dispatch_button(unsigned kind)
{
    static const app_event_id_t events[] = {APP_EVT_BUTTON_SHORT, APP_EVT_BUTTON_DOUBLE, APP_EVT_BUTTON_LONG};
    if(kind >= 3) abort();
    on_app_event(NULL, NULL, events[kind], NULL);
    if(display_locks) abort();
}
void test_poll_ui(void) { ui_poll_timer(NULL); }
void test_dispatch_frame_ready(void) {
    on_app_event(NULL,NULL,APP_EVT_APP_FRAME_READY,NULL);
    if(display_locks)abort();
}
