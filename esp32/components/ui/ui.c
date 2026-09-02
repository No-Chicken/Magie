#include "ui.h"
#include "common/lv_lib_pm.h"
#include "common/lv_i18n.h"
#include "common/ui_notify.h"
#include "pages/ui_page_startup.h"
#include "pages/ui_page_home.h"
#include "pages/ui_page_home_panel.h"
#include "pages/ui_page_gif.h"
#include "pages/ui_page_settings.h"
#include "pages/ui_page_ota.h"
#include "pages/ui_page_shutdown.h"
#include "pages/ui_page_charge.h"

#include "app_bridge.h"
#include "bsp_display.h"
#include "esp_log.h"
#include "lvgl.h"

#include <string.h>

static const char *TAG = "ui";

/* 通道 3：读最新的变量快照，喂给面板。跑在 LVGL 任务里，所以这里改控件不用取
   显示锁；读本身只是一次带互斥的结构体拷贝，不碰总线，所以挂在定时器上是白拿的。

   「主动轮询而不是被推」正是这条通道的意义：PMIC 任务按它自己的 5 s 节奏覆盖写，
   这里按自己的节奏读，两边都不必知道对方的频率。

   非 ESP_OK 的两种情况都按「这轮没有新值」处理，别管控件，让它继续画上一个值：
   NOT_FOUND 是第一次 PMIC 读数还没落地（开机头几秒的正常状态，画 0% 反而是错的），
   TIMEOUT 是没抢到快照锁（见 app_bridge.c，本不该发生）。 */
static void ui_poll_timer(lv_timer_t *t)
{
    (void)t;
    app_battery_t batt;
    if (app_snapshot_battery_get(&batt) == ESP_OK) {
        ui_page_home_panel_set_battery(batt.percent);
        ui_page_charge_set_battery(batt.percent);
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
    case APP_EVT_CHARGING_CHANGED: {
        const app_charging_t *chg = (const app_charging_t *)data;
        if (chg) {
            ESP_LOGI(TAG, "charger %s, %s", chg->usb_present ? "in" : "out",
                     chg->charging ? "charging" : "not charging");
            bsp_display_lock(0xFFFFFFFF);    /* 不在 LVGL 任务，必须加锁 */
            ui_page_home_panel_set_charging(chg->charging);
            ui_page_charge_set_charging(chg->charging);

            /* 插拔线切换充电页。用 usb_present 而不是 charging 判断进出：充满之后
               charging 变假但线还插着，那时页面该留着并显示「充电完成」，而不是
               自己消失。
               开机自检的第一次广播也会走到这里（task_pmic.c 用第一次读数播种），
               所以带着线开机就直接进充电页 —— 这正是想要的。
               push/pop 而不是 goto：拔线要回到插线前那一页。curr 的判断是防重入：
               充满时会再来一次广播，那时已经在充电页上了，不能再 push 一层。 */
            const char *curr = lv_lib_pm_current();
            bool on_charge = curr && strcmp(curr, "charge") == 0;
            if (chg->usb_present && !on_charge) {
                /* 开机页还在跑启动动画时不抢它，否则动画的 goto("home") 会
                   紧跟着把充电页顶掉，看起来像闪了一下。 */
                if (curr && strcmp(curr, "startup") != 0) {
                    lv_lib_pm_push("charge");
                }
            } else if (!chg->usb_present && on_charge) {
                if (lv_lib_pm_can_pop()) {
                    lv_lib_pm_pop();
                } else {
                    lv_lib_pm_goto("home");
                }
            }
            bsp_display_unlock();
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
    lv_lib_pm_register(&ui_page_gif);
    lv_lib_pm_register(&ui_page_settings);
    lv_lib_pm_register(&ui_page_ota);
    lv_lib_pm_register(&ui_page_shutdown);
    lv_lib_pm_register(&ui_page_charge);

    lv_timer_create(ui_poll_timer, 50, NULL);

    /* 注册 ANY_ID，由 on_app_event 里的 switch 决定哪些要转给页面。这样以后
       新增事件只改那个 switch，不用再加一次注册。 */
    app_event_handler_register(ESP_EVENT_ANY_ID, on_app_event, NULL);

    lv_lib_pm_goto("startup");
}
