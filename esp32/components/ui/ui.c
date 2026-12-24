#include "ui.h"
#include "ui_internal.h"
#include "ui_fonts.h"
#include "common/lv_lib_pm.h"
#include "common/lv_i18n.h"
#include "common/ui_language.h"
#include "common/ui_notify.h"
#include "ui_input.h"
#include "common/ui_asset_picker.h"
#include "common/ui_apps_mobile_dialog.h"
#include "common/ui_charge_ring.h"
#include "pages/menu/views/ui_menu_views.h"
#include "pages/system/ui_page_startup.h"
#include "pages/home/ui_page_home.h"
#include "pages/home/ui_page_home_panel.h"
#include "pages/gif/ui_page_gif.h"
#include "pages/system/ui_page_shutdown.h"
#include "pages/system/ui_page_charge.h"
#include "pages/menu/ui_menu_host.h"
#include "pages/apps/ui_page_apps.h"
#include "ui_debug.h"

#include "app_bridge.h"
#include "svc_apps.h"
#include "svc_apps_mic.h"
#include "svc_settings.h"
#include "svc_power.h"
#include "svc_ota.h"
#include "svc_assets.h"
#include "bsp_display.h"
#include "esp_log.h"
#include "lvgl.h"

#include <string.h>
#include <stdint.h>

static const char *TAG = "ui";


#define CHARGE_IDLE_RETURN_MS (15000)
static bool s_usb_present = false;
static bool s_charge_full = false;
static int32_t s_battery_percent = -1;
/* 插线不算操作，空闲时间可能早已超过阈值；从插线时刻重新计，否则一插上就跳页。 */
static uint32_t s_charge_idle_start;

/* event loop 只复制状态，控件更新和页面重建交给 LVGL 任务。
   读写均受显示锁保护；连续广播覆盖为最新值，不保留 event payload 指针。 */
static app_charging_t s_pending_charge;
static bool s_charge_pending;
static uint32_t s_last_idle_exemption;

static bool ui_app_session_active(const char *curr)
{
    if (curr && strcmp(curr, "app") == 0) return true;
    /* launch 先发布 session，worker 随后才把 READY 改为 STARTING。
       保护切页前的启动窗口；停止清零或启动失败后恢复充电导航。 */
    svc_apps_status_t status;
    return svc_apps_status_get(&status) == ESP_OK && status.session != 0 &&
           (status.state == SVC_APPS_READY || status.state == SVC_APPS_STARTING ||
            status.state == SVC_APPS_RUNNING);
}

static void mic_indicator_poll(void)
{
    static lv_obj_t *dot;
    static bool refreshed;
    if (!svc_apps_mic_requested()) {
        if (dot) lv_obj_delete(dot);
        refreshed = false;
        return;
    }
    if (!dot) {
        dot = lv_obj_create(lv_layer_sys());
        if (!dot) { svc_apps_mic_force_close(); return; }
        lv_obj_null_on_delete(&dot);
        lv_obj_remove_style_all(dot);
        lv_obj_remove_flag(dot, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(dot, 12, 12);
        lv_obj_align(dot, LV_ALIGN_TOP_MID, 0, 5);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot, lv_color_hex(0xff302d), 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    }
#ifdef ESP_PLATFORM
    /* 应用直出下一帧检测系统图层后退回 LVGL，届时再启动采集。 */
    if (bsp_display_direct_active_get()) return;
#endif
    if (!refreshed) {
        lv_refr_now(NULL);
        refreshed = true;
    }
    svc_apps_mic_indicator_visible();
}

static void ui_apply_auto_lock(void)
{
    const char *curr = lv_lib_pm_current();
    if (!curr || !strcmp(curr, "startup") || !strcmp(curr, "shutdown") ||
        ui_page_home_is_locked() || lv_display_get_screen_loading(NULL)) return;

    /* 包括等待 START、配对、接收和同步校验阶段，防止切页关闭传输通道。
       结束后从最后一次保护轮询重新计时，不能立即消耗此前累积的空闲时间。 */
    svc_ota_status_t ota = {0};
    svc_assets_status_t assets = {0};
    svc_apps_receive_status_t receive = {0};
    /* 充电展示页自己负责变暗和熄屏，留在这里才是桌面展示。 */
    bool busy = !strcmp(curr, "charge") || (ui_app_session_active(curr) && !svc_apps_screen_idle_allowed(s_battery_percent,s_usb_present)) || ui_menu_host_busy() ||
                ui_page_apps_busy() || ui_page_home_pairing_pending() ||
                ui_apps_mobile_dialog_active() || ui_menu_apps_modal_active();
    if (svc_ota_status_get(&ota) != ESP_OK ||
        svc_assets_status_get(&assets) != ESP_OK ||
        svc_apps_receive_status_get(&receive) != ESP_OK) busy = true;
    busy |= ota.state == SVC_OTA_STATE_WAITING || ota.state == SVC_OTA_STATE_RECEIVING ||
            ota.state == SVC_OTA_STATE_SUCCESS || ota.pairing_open || ota.passkey_visible ||
            assets.state == SVC_ASSETS_STATE_RECEIVING || receive.listening ||
            receive.state == SVC_APPS_RECEIVE_DATA || receive.state == SVC_APPS_RECEIVE_VERIFYING;
    /* 保持按住也属于操作；不在一笔触摸或切屏回调中销毁它的对象。 */
    lv_indev_t *indev = NULL;
    while ((indev = lv_indev_get_next(indev)))
        if (lv_indev_get_state(indev) == LV_INDEV_STATE_PRESSED) busy = true;
    if (busy) {
        s_last_idle_exemption = lv_tick_get();
        return;
    }
    uint32_t idle = LV_MIN(lv_display_get_inactive_time(NULL), lv_tick_get() - s_last_idle_exemption);
    uint32_t timeout = (uint32_t)svc_settings_lock_timeout_get() * 1000U;
    if (!timeout || idle < timeout)
        return;
    if (strcmp(curr, "home") && lv_lib_pm_goto_dir("home", LV_LIB_PM_DIR_NONE) != ESP_OK)
        return;
    (void)ui_page_home_lock();
}

static void ui_apply_charging(void)
{
    if (!s_charge_pending) return;
    s_charge_pending = false;
    const app_charging_t chg = s_pending_charge;
    ui_page_home_panel_set_charging(chg.charging);
    ui_page_charge_set_charging(chg.charging, chg.full);

    const char *curr = lv_lib_pm_current();
    bool on_charge = curr && strcmp(curr, "charge") == 0;
    bool rising_edge = chg.usb_present && !s_usb_present;
    bool falling_edge = !chg.usb_present && s_usb_present;
    bool full_edge = chg.full && !s_charge_full;
    s_usb_present = chg.usb_present;
    s_charge_full = chg.full;

    /* 自动锁屏也一起重新计，否则静置的设备插线后可能先锁屏，展示页永远进不去。 */
    if (rising_edge) s_charge_idle_start = s_last_idle_exemption = lv_tick_get();
    /* 插线环不跳页，所以传输和弹窗也不用拦它；只有子应用不受打扰，开机页不画。 */
    bool ring_allowed = curr && strcmp(curr, "startup") != 0 && strcmp(curr, "shutdown") != 0 &&
                        !on_charge && !ui_app_session_active(curr);
    if (falling_edge) {
        ui_charge_ring_dismiss();
        if (on_charge) ui_page_charge_back(LV_LIB_PM_DIR_AUTO);
    } else if (ring_allowed && rising_edge) {
        ui_charge_ring_play(s_battery_percent, ui_page_home_is_locked());
    } else if (ring_allowed && full_edge && !ui_page_home_is_locked()) {
        ui_charge_ring_play_full();
    }
}

static void ui_update_sleep_ready(void)
{
    bool ready = ui_page_home_sleep_ready() && !lv_display_get_screen_loading(NULL) &&
                 !ui_charge_ring_active() && !ui_apps_mobile_dialog_active() &&
                 !ui_menu_apps_modal_active();
    if (ready) {
        svc_ota_status_t ota = {0};
        svc_assets_status_t assets = {0};
        svc_apps_receive_status_t receive = {0};
        svc_apps_connection_t connection = {0};
        ready = svc_ota_status_get(&ota) == ESP_OK &&
                svc_assets_status_get(&assets) == ESP_OK &&
                svc_apps_receive_status_get(&receive) == ESP_OK &&
                svc_apps_connection_get(&connection) == ESP_OK;
        if (ready)
            ready = !ota.connected && !ota.pairing_open && !ota.passkey_visible &&
                    ota.state != SVC_OTA_STATE_WAITING && ota.state != SVC_OTA_STATE_RECEIVING &&
                    ota.state != SVC_OTA_STATE_SUCCESS &&
                    assets.state != SVC_ASSETS_STATE_RECEIVING && !receive.listening &&
                    receive.state != SVC_APPS_RECEIVE_DATA && receive.state != SVC_APPS_RECEIVE_VERIFYING &&
                    !connection.connected && !connection.pairing_open && !connection.passkey_visible;
    }
    /* 全黑时不理会触摸，误触不会亮屏，也不会推迟休眠。 */
    bool dark = ready && ui_page_home_is_dark();
    lv_indev_t *input = NULL;
    while (!dark && (input = lv_indev_get_next(input)))
        if (lv_indev_get_state(input) == LV_INDEV_STATE_PRESSED) ready = false;
    svc_power_screen_off_set(dark);
    svc_power_sleep_ready_set(ready);
}

/* 读最新值快照，喂给面板。 */
void ui_poll_timer(lv_timer_t *t)
{
    if (svc_power_touch_wake_take()) ui_page_home_touch_wake();
    /* 切页销毁旧 Home 时恢复失败，后续轮询继续重试，避免应用长期停在锁屏模式。 */
    if (!ui_page_home_is_locked() && svc_power_low_power_get())
        (void)svc_power_low_power_set(false);
    mic_indicator_poll();
    svc_apps_brightness_poll();
    (void)t; /* 唤醒后的输入反馈使用正常的 50 ms 轮询。 */
    app_battery_t batt;
    if (app_snapshot_battery_get(&batt) == ESP_OK) {
        ui_page_home_panel_set_battery(batt.percent);
        ui_page_charge_set_battery(batt.percent);
        s_battery_percent = batt.percent;
    }

    /* 切屏时保留 pending，不能吞掉拔线边沿；动画结束后再处理最新状态。
       充电事件引发的 build/destroy 在本定时器的 LVGL 栈上执行。 */
    if (lv_display_get_screen_loading(NULL)) { svc_power_sleep_ready_set(false); return; }
    if (!ui_menu_apps_modal_active()) ui_apps_mobile_dialog_poll();
    ui_apply_charging();
    if (!lv_display_get_screen_loading(NULL) && !ui_apps_mobile_dialog_active() && !ui_menu_apps_modal_active()) ui_page_apps_poll();
    if (lv_display_get_screen_loading(NULL)) { svc_power_sleep_ready_set(false); return; }

    ui_apply_auto_lock();

    const char *curr = lv_lib_pm_current();
    bool on_charge = curr && strcmp(curr, "charge") == 0;
    /* 子应用的直出画面看到顶层有可见对象就会退回合成，这里不能留着环。 */
    if (ui_charge_ring_active() && ui_app_session_active(curr)) ui_charge_ring_stop();
    if (svc_settings_charge_screen_get() && s_usb_present && !on_charge && !ui_app_session_active(curr) &&
        !ui_apps_mobile_dialog_active() && !ui_menu_apps_modal_active() && !ui_menu_host_busy() && !ui_page_apps_busy() && !ui_page_home_pairing_pending() &&
        !ui_page_home_is_locked() && !ui_asset_picker_active()) {
        uint32_t idle_ms = LV_MIN(lv_display_get_inactive_time(NULL), lv_tick_elaps(s_charge_idle_start));
        if (idle_ms >= CHARGE_IDLE_RETURN_MS) {
            if (curr && strcmp(curr, "startup") != 0) {
                ui_charge_ring_stop();
                ui_page_charge_enter();
            }
        }
    }
    ui_update_sleep_ready();
}

static void ui_apply_key(void *key)
{
    /* 仅传枚举值，不保留事件 payload 或页面指针。切页和 build/destroy
     * 必须使用 LVGL 任务栈，显示锁不能扩大 sys_evt 的小栈。 */
    ui_input_key((ui_notify_id_t)(uintptr_t)key);
}

/* Channel 2: 广播事件 -> 当前页。这个 handler 跑在 event loop 任务里
   （不是 LVGL 任务），所以碰 LVGL 之前必须先取显示锁。
   app_event_id_t -> ui_notify_id_t 的映射只在这一处，页面因此不必知道
   通知是从 esp_event 来的。 */
static void on_app_event(void *arg, esp_event_base_t base,
                         int32_t id, void *data)
{
    (void)arg; (void)base;
    svc_power_wake();

    int notify_id;
    switch ((app_event_id_t)id) {
    case APP_EVT_APP_FRAME_READY:
        if (bsp_display_lock(0xFFFFFFFF) == ESP_OK) {
            ui_page_apps_frame_ready();
            bsp_display_unlock();
        }
        return;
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
        notify_id = UI_NOTIFY_KEY_SHORT;
        break;
    case APP_EVT_BUTTON_DOUBLE:
        ESP_LOGI(TAG, "button: double press");
        notify_id = UI_NOTIFY_KEY_DOUBLE;
        break;
    case APP_EVT_BUTTON_LONG:
        ESP_LOGI(TAG, "button: long press");
        notify_id = UI_NOTIFY_KEY_LONG;
        break;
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

    if (bsp_display_lock(0xFFFFFFFF) != ESP_OK) return;
    if (notify_id == UI_NOTIFY_KEY_SHORT || notify_id == UI_NOTIFY_KEY_DOUBLE || notify_id == UI_NOTIFY_KEY_LONG) {
        lv_display_trigger_activity(NULL);
        if (!lv_display_get_screen_loading(NULL) &&
            lv_async_call(ui_apply_key, (void *)(uintptr_t)notify_id) != LV_RESULT_OK)
            ESP_LOGE(TAG, "could not queue key event");
    } else lv_lib_pm_notify(notify_id, data);
    bsp_display_unlock();
}

void ui_events_register(void)
{
    app_event_handler_register(ESP_EVENT_ANY_ID, on_app_event, NULL);
}

void ui_init(void)
{
    ui_fonts_init();
    ui_language_init();
    ui_page_apps_init_fonts();

    lv_lib_pm_init();
    lv_lib_pm_register(&ui_page_startup);
    lv_lib_pm_register(&ui_page_home);
    lv_lib_pm_register(&ui_page_gif);
    lv_lib_pm_register(&ui_page_shutdown);
    lv_lib_pm_register(&ui_page_charge);
    lv_lib_pm_register(&ui_page_apps_list);
    lv_lib_pm_register(&ui_page_pairing);
    lv_lib_pm_register(&ui_page_apps);
    lv_lib_pm_register(&ui_page_app_install);

    lv_timer_create(ui_poll_timer, 50, NULL);
#if CONFIG_MAGIE_EEDB
    ui_debug_init();
#endif

    /* 统一注册 APP_EVENTS，事件到 UI 通知的映射由 on_app_event 集中处理。 */
    ui_events_register();

    lv_lib_pm_goto("startup");
}
