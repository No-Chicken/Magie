#include "ui.h"
#include "common/lv_lib_pm.h"
#include "common/lv_i18n.h"
#include "common/ui_notify.h"
#include "pages/ui_page_startup.h"
#include "pages/ui_page_home.h"
#include "pages/ui_page_home_panel.h"
#include "pages/ui_page_settings.h"

#include "app_bridge.h"
#include "bsp_eebadge.h"
#include "esp_log.h"
#include "lvgl.h"

static const char *TAG = "ui";

/* Channel 3: read the latest battery snapshot and push it at the panel.
   Runs in the LVGL task, so updating widgets here needs no display lock, and the
   read itself is just a mutex-protected struct copy -- no bus traffic, so calling
   it on a timer is free.

   Polling rather than being pushed at is the point of this channel: the PMIC task
   overwrites at its own 5 s cadence, this reads at its own, and neither has to
   know the other's rate. NOT_FOUND simply means the first PMIC reading has not
   landed yet, which is normal for the first seconds after boot -- leave the widget
   alone rather than drawing a 0%. */
static void ui_poll_timer(lv_timer_t *t)
{
    (void)t;
    app_battery_t batt;
    if (app_snapshot_battery_get(&batt) == ESP_OK) {
        ui_page_home_panel_set_battery(batt.percent);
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
    /* 硬件输入。目前只打 LOG 验证「BSP -> app -> app_bridge -> UI」这条链路是
       通的，还没有页面消费它们，所以直接 return，不往页面投递。
       接到具体功能时（短按返回上一页、摇一摇触发动画）把这里改成
       notify_id = UI_NOTIFY_xxx 并在 ui_notify.h 加对应的 id。
       注意这里在 event loop 任务里，日志之外的任何 LVGL 操作都必须走下面的
       bsp_display_lock。 */
    case APP_EVT_BUTTON_SHORT:
        ESP_LOGI(TAG, "button: short press");
        return;
    case APP_EVT_BUTTON_DOUBLE:
        ESP_LOGI(TAG, "button: double press");
        return;
    case APP_EVT_BUTTON_LONG:
        ESP_LOGI(TAG, "button: long press");
        return;
    case APP_EVT_BUTTON_POWER:
        ESP_LOGI(TAG, "button: power key tapped");
        return;
    case APP_EVT_SHAKE:
        ESP_LOGI(TAG, "shake detected");
        return;
    case APP_EVT_LOW_BATTERY:
        ESP_LOGW(TAG, "battery low");
        return;
    /* 充电器插拔。payload 是 app_charging_t，状态直接带过来了，不用再去问
       svc。同样先只打 LOG：接到功能时该投一个 UI_NOTIFY_CHARGING_CHANGED，
       让当前页面自己换电池图标。
       注意 usb_present 和 charging 是两个问题——充满之后 charging 变 false 但
       线还插着，图标该显示"已充满"而不是"未充电"。 */
    case APP_EVT_CHARGING_CHANGED: {
        const app_charging_t *chg = (const app_charging_t *)data;
        if (chg) {
            ESP_LOGI(TAG, "charger %s, %s", chg->usb_present ? "in" : "out",
                     chg->charging ? "charging" : "not charging");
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
    lv_i18n_init(LV_I18N_LANG_EN);

    lv_lib_pm_init();
    lv_lib_pm_register(&ui_page_startup);
    lv_lib_pm_register(&ui_page_home);
    lv_lib_pm_register(&ui_page_settings);

    lv_timer_create(ui_poll_timer, 50, NULL);

    /* 注册 ANY_ID，由 on_app_event 里的 switch 决定哪些要转给页面。这样以后
       新增事件只改那个 switch，不用再加一次注册。 */
    app_event_handler_register(ESP_EVENT_ANY_ID, on_app_event, NULL);

    lv_lib_pm_goto("startup");
}
