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

#include "app_bridge.h"
#include "bsp_display.h"
#include "esp_log.h"
#include "lvgl.h"

#include <string.h>

static const char *TAG = "ui";


#define CHARGE_IDLE_RETURN_MS (15000)
static bool s_usb_present = false;

/* event loop 只复制状态，控件更新和页面重建交给 LVGL 任务。
   读写均受显示锁保护；连续广播覆盖为最新值，不保留 event payload 指针。 */
static app_charging_t s_pending_charge;
static bool s_charge_pending;

static void ui_apply_charging(void)
{
    if (!s_charge_pending) return;
    s_charge_pending = false;
    const app_charging_t chg = s_pending_charge;
    ui_page_home_panel_set_charging(chg.charging);
    ui_page_charge_set_charging(chg.charging);

    const char *curr = lv_lib_pm_current();
    bool on_charge = curr && strcmp(curr, "charge") == 0;
    bool rising_edge = chg.usb_present && !s_usb_present;
    bool falling_edge = !chg.usb_present && s_usb_present;
    s_usb_present = chg.usb_present;

    if (rising_edge && !on_charge && !ui_page_home_is_locked() &&
        !ui_asset_picker_active() && !ui_menu_host_busy() && !ui_page_home_transfer_pending()) {
        /* 启动页完成后由空闲逻辑决定是否进入充电页。 */
        if (curr && strcmp(curr, "startup") != 0) {
            ui_page_charge_enter(false);
        }
    } else if (falling_edge && on_charge) {
        ui_page_charge_back(LV_LIB_PM_DIR_AUTO);
    }
}

/* 通道 3：读最新的变量快照，喂给面板。 */
static void ui_poll_timer(lv_timer_t *t)
{
    (void)t;
    app_battery_t batt;
    if (app_snapshot_battery_get(&batt) == ESP_OK) {
        ui_page_home_panel_set_battery(batt.percent);
        ui_page_charge_set_battery(batt.percent);
    }

    /* 切屏时保留 pending，不能吞掉拔线边沿；动画结束后再处理最新状态。
       充电事件引发的 build/destroy 在本定时器的 LVGL 栈上执行。 */
    if (lv_display_get_screen_loading(NULL)) return;
    ui_apply_charging();
    if (lv_display_get_screen_loading(NULL)) return;

    const char *curr = lv_lib_pm_current();
    bool on_charge = curr && strcmp(curr, "charge") == 0;
    if (s_usb_present && !on_charge && !ui_menu_host_busy() && !ui_page_home_transfer_pending() &&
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
            if (bsp_display_lock(0xFFFFFFFF) == ESP_OK) {
                s_pending_charge = *chg;
                s_charge_pending = true;
                bsp_display_unlock();
            }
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

    /* 统一注册 APP_EVENTS，事件到 UI 通知的映射由 on_app_event 集中处理。 */
    app_event_handler_register(ESP_EVENT_ANY_ID, on_app_event, NULL);

    lv_lib_pm_goto("startup");
}
