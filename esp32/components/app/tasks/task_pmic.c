/*
 * PMIC 任务：采集电源状态，发布电量快照和离散事件。
 *
 * PMIC_IRQ 负责插拔的即时响应，轮询负责刷新电量百分比（那是连续量，PMIC
 * 不会为掉了 1% 发中断）并给中断兜底。中断不减少工作量：每次醒来都走同一套流程，判断
 * 依据一律是轮询读回的状态，中断标志只打日志——所以丢一次中断只是慢一轮，不会丢事件。
 * 接不上中断（板型没引线或 ISR 装不上）就退回纯轮询，功能不缺。
 *
 * 出去两条通道：百分比走快照（只有最新读数有意义），APP_EVT_LOW_BATTERY /
 * APP_EVT_CHARGING_CHANGED 走广播（离散变化——UI 反应一次，不是每轮被告知一遍）。
 * 这里不碰 LVGL。
 */
#include "task_pmic.h"

#include <inttypes.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "app_bridge.h"
#include "bsp_pmic.h"
#include "svc_power.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "task_pmic";

// 轮询周期。中断模式下是最长等待时间，轮询模式下是固定间隔。
#define PMIC_POLL_MS            (5000)

/* 这个任务自己的句柄，给 ISR 回调发 notify 用。 */
static TaskHandle_t s_task_handle = NULL;

/* 完整状态日志间隔，单位 ms；0 表示关闭。 */
#define PMIC_LOG_PERIOD_MS      (30000)

/* 订阅状态变化 IRQ 以唤醒采集；硬件保护参数由 svc_power 管理。 */
#define PMIC_IRQ_MASK  (BSP_PMIC_IRQ_VBUS_INSERT  | \
                        BSP_PMIC_IRQ_VBUS_REMOVE  | \
                        BSP_PMIC_IRQ_CHARGE_DONE  | \
                        BSP_PMIC_IRQ_CHARGE_START | \
                        BSP_PMIC_IRQ_BATT_WARN)

/*
 * ISR 上下文。只做叫醒——清中断标志要走 I2C，那必须在任务里做。
 *
 * 用 notify 而不是信号量：只有一个等待源，notify 更轻，而且天然带合并语义——连着来两个
 * 中断只会让等待返回一次，而我们本来就只需要读一次全量状态。
 */
static void IRAM_ATTR pmic_irq_cb(void *arg)
{
    (void)arg;
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(s_task_handle, &woken);
    portYIELD_FROM_ISR(woken);
}

static void pmic_task(void *arg)
{
    (void)arg;

    if (bsp_pmic_init() != ESP_OK) {
        /* 要么板型里没有 PMIC，要么这颗芯片没应答。两种都不会自己好——芯片是焊死的
           ——所以重试没有意义。bsp_pmic_init() 已经打过具体原因了。 */
        ESP_LOGE(TAG, "PMIC unavailable, battery reporting disabled");
        vTaskDelete(NULL);
        return;
    }

    /* 接中断。接上了插拔就是几毫秒响应，接不上退回纯轮询（最多等一个周期）。 */
    esp_err_t irq_err = bsp_pmic_irq_enable(PMIC_IRQ_MASK, pmic_irq_cb, NULL);
    const bool irq_ok = (irq_err == ESP_OK);
    if (irq_ok) {
        ESP_LOGI(TAG, "interrupt-driven (polling every %d ms for battery level)", PMIC_POLL_MS);
    } else {
        ESP_LOGW(TAG, "IRQ unavailable (%s), polling every %d ms",
                 esp_err_to_name(irq_err), PMIC_POLL_MS);
    }

    /* 加锁存，这样警告只在往下掉的时候发一次，而不是每次轮询发一次。电量回升过阈值
       后复位，所以之后再拔掉充电器还会再警告。 */
    bool warned = false;
    /* 上次打完整状态日志的时刻。播种成「很久以前」，让第一个采样就打一条。 */
    uint32_t since_log = (uint32_t)(esp_timer_get_time() / 1000) - PMIC_LOG_PERIOD_MS;

    /* 上一次的充电器状态，用于边沿检测。用第一次真实读数来播种而不是给个猜的初值，
       这样开机不会凭空造出一次跳变——所以才有单独那个「读过一次了吗」的标志，而不是
       直接给初值。 */
    bool had_charge_state = false;
    app_charging_t last_charge = { 0 };

    while (true) {
        /* 每轮开头清中断锁存。不清，IRQ 脚一直被拉低，下降沿就再也不会出现——中断只会
           有效一次。所以哪怕这轮是超时醒的也照样清：标志是锁存的，来源无关。

           读回的标志只用来打日志，判断充电状态变化靠的是下面对整体状态的比较。 */
        if (irq_ok) {
            uint32_t flags = 0;
            if (bsp_pmic_irq_read_and_clear(&flags) == ESP_OK && flags) {
                ESP_LOGD(TAG, "irq flags 0x%02" PRIX32, flags);
            }
        }

        bsp_pmic_status_t st;
        esp_err_t err = bsp_pmic_get_status(&st);
        if (err != ESP_OK) {
            /* 一次读失败是总线打了个嗝；屏幕的触摸控制器和另外四个器件共用这条总线。
               跳过这个采样。 */
            ESP_LOGW(TAG, "status read failed: %s", esp_err_to_name(err));
            vTaskDelay(pdMS_TO_TICKS(PMIC_POLL_MS));
            continue;
        }

        /* 事件总线：充电器来了或走了。边沿触发，UI 每次插拔只被告知一次。两个字段都要比，
           因为充满的电池插着 USB 是 usb_present 真、charging 假，那是另一个图标。

           投出栈上局部变量的地址是安全的：esp_event_post 会把 data_size 个字节拷进
           loop 的队列里。 */
        const app_charging_t chg = {
            .usb_present = st.vbus_present,
            .charging    = st.charging,
            .full        = st.vbus_present && st.charge_state == BSP_PMIC_CHARGE_DONE,
        };
        if (!had_charge_state) {
            /* 第一次读数：拿它当基线并且广播出去，这样带着线开机的胸牌也能显示
               充电图标。 */
            had_charge_state = true;
            last_charge      = chg;
            app_event_post(APP_EVT_CHARGING_CHANGED, &chg, sizeof(chg));
        } else if (chg.usb_present != last_charge.usb_present ||
                   chg.charging    != last_charge.charging ||
                   chg.full        != last_charge.full) {
            last_charge = chg;
            ESP_LOGI(TAG, "charger %s, %s | batt %d%% %dmV %s",
                     chg.usb_present ? "in" : "out",
                     chg.charging ? "charging" : "not charging",
                     st.battery_percent, st.battery_mv,
                     st.battery_connected ? "connected" : "absent");
            app_event_post(APP_EVT_CHARGING_CHANGED, &chg, sizeof(chg));
        }

        /* 最新值快照：状态栏要画的那个数字。轮询在这里是不可替代的——百分比是连续量，PMIC
           不会为掉了 1% 发中断。即使是 -1（没装电池、只靠 USB 跑）也发布：那是 UI 需要
           和「还没读到」区分开的真实状态。 */
        const app_battery_t batt = {
            .percent      = st.battery_percent,
            .millivolts = st.battery_mv, .charging = chg.charging, .full = chg.full,
            .timestamp_ms = (uint32_t)(esp_timer_get_time() / 1000),
        };
        app_snapshot_battery_publish(&batt);

        const int warn_percent = svc_power_battery_warn_percent_get();
        if (st.battery_percent >= 0) {
            /* 事件总线：那条离散的警告。充电时不发——电量正在往上走，而插着线弹一个
               「电量低」是噪音。 */
            if (!st.charging && st.battery_percent <= warn_percent) {
                if (!warned) {
                    warned = true;
                    ESP_LOGW(TAG, "battery low: %d%%", st.battery_percent);
                    app_event_post(APP_EVT_LOW_BATTERY, NULL, 0);
                }
            } else if (st.battery_percent > warn_percent) {
                warned = false;
            }
        }

#if PMIC_LOG_PERIOD_MS
        /* 用时间戳而不是累加周期：中断会让等待提前结束，累加就会把日志打得越来越勤。 */
        const uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000);
        if (now_ms - since_log >= PMIC_LOG_PERIOD_MS) {
            since_log = now_ms;
            ESP_LOGI(TAG, "batt %d%% %dmV %s | vbus %s | %s",
                     st.battery_percent, st.battery_mv,
                     st.battery_connected ? "connected" : "absent",
                     st.vbus_present ? "in" : "out",
                     bsp_pmic_charge_state_str(st.charge_state));
        }
#else
        (void)since_log;
#endif

        /* 等下一次采样，中断可以把它提前结束。清零式等待（xClearCountOnExit = pdTRUE）：
           连着来的多个中断合并成一次唤醒就够，下一轮本来就是读一次全量状态。 */
        if (irq_ok) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(PMIC_POLL_MS));
        } else {
            vTaskDelay(pdMS_TO_TICKS(PMIC_POLL_MS));
        }
    }
}

void task_pmic_start(void)
{
    /* 优先级 4，和其他业务任务一致：高于 idle，低于 LVGL adapter。大部分时间阻塞在
       等待里，所以栈只按 I2C 路径和那条日志的需要给。

       句柄存进 s_task_handle 给 ISR 回调用。用 xTaskCreate 的出参而不是让任务自己
       调 xTaskGetCurrentTaskHandle()：中断是在任务内部才使能的，所以那时句柄一定已经
       写好了，不存在 ISR 拿到空指针的窗口。 */
    xTaskCreate(pmic_task, "pmic", 3072, NULL, 4, &s_task_handle);
}
