/*
 * PMIC 任务：读 AXP2101，并给它做配置。
 *
 * 按人的节奏轮询。电量的变化速度不足以让别的方案更划算，而另一个选择——PMIC 自己
 * 在 GPIO45 上的中断——不可用：锁定的那版 XPowersLib 读中断状态寄存器时字节序是
 * 反的，导致每个 isXxxIrq() 都失效。见 bsp_pmic.cpp 顶部的注释。
 *
 * 出去两条通道：百分比走快照（只有最新读数有意义），APP_EVT_LOW_BATTERY /
 * APP_EVT_CHARGING_CHANGED 走广播（离散变化——UI 反应一次，不是每 5 s 被告知一遍）。
 * 这里不碰 LVGL。
 */
#include "task_pmic.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "app_bridge.h"
#include "bsp_eebadge.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "task_pmic";

/* 轮询间隔。5 s：任何合理负载下百分比在这段时间里变化不到 1%，而插上充电器也能在
   一个周期内被看到。 */
#define PMIC_POLL_MS            (5000)

/* ---------------------------------------------------------------------------
 * DIY 配置，开机时写一次。
 *
 * 放这里而不放 BSP，因为每一项都是产品决策——装了多大的电池、长按多久算长——不是
 * AXP2101 的属性。BSP 提供旋钮，这个任务决定旋到几。
 *
 * 这些值在断电后仍留在 PMIC 的寄存器里（它靠 VRTC 常电），但拆掉电池就会复位，所以
 * 每次开机重写，而不是手动设一次了事。
 * ------------------------------------------------------------------------- */

/*
 * 充电限流，mA。BSP 会向下取整到芯片支持的档位。
 *
 * 充电器配成了开关（SW）模式而不是线性模式，所以高档位在热上是可用的——线性充电会
 * 把 (Vbus - Vbat) x I 全耗在 PMIC 封装里，不管电池能吃多少都只能设很低。于是限制
 * 这个数字的只有电池本身，而不是 PMIC 的发热。
 *
 * 300 mA 是刻意保守的，因为这块板子装的电池容量在仓库里没有任何记录。经验法则是
 * 0.5C，所以 300 mA 适合 600 mAh 及以上的电池。等确认了电池型号再往上调：给小软包
 * 电池超过额定电流充电，就是它们鼓包的原因。
 */
#define PMIC_CHARGE_CURRENT_MA  (300)

/*
 * 电源键长按时长。由 PMIC 在硬件里执行，所以即使固件完全读不到这个键也照样有效
 * （经 Q1 的 GPIO3 读取支路只有 0.98 V，在 MOSFET 阈值以下——见 board.h）。
 *
 * 512 ms 开机：长到不会在包里被蹭醒，短到不觉得是坏的。4 s 强制关机：比任何有意的
 * 开机按压都长，所以两个手势不会混淆。
 *
 * 注意关机阈值是在跟什么竞争：固件自己的有序关机（svc_power_off）跑在软件里，所以
 * 定这么短的硬件切电会在用户按穿一次 UI 关机时赢得竞争。这是有意的取舍——硬件切电
 * 是固件卡死时的逃生口。如果哪天有序关机路径里多了不能被打断的活（刷 NVS、关文件），
 * 把它调到 6s/8s。
 */
#define PMIC_PRESS_ON           BSP_PMIC_PRESS_ON_512MS
#define PMIC_PRESS_OFF          BSP_PMIC_PRESS_OFF_4S

/*
 * 低电保护，百分比。由 PMIC 在硬件里执行，所以这个固件卡死了它照样管用——这正是
 * 全部意义所在，因为锂电池过放是不可逆的损伤，而一个轮询任务不是安全机制。
 *
 * 15% 警告，此时还有时间反应；5% 切电。不是 0%：电量计是估的，这个余量就是留给它
 * 的误差的。
 */
#define PMIC_WARN_PERCENT       (15)
#define PMIC_SHUTDOWN_PERCENT   (5)

/*
 * 周期性的完整状态日志。暂时按 30 s 开着：这颗 PMIC 从没在硬件上跑过，而这条日志
 * 就是让 USB 插拔测试能在串口上被读懂的东西。确认充电和电量计之后设成 0。
 */
#define PMIC_LOG_PERIOD_MS      (30000)

/* 应用上面那些参数。失败只警告不致命：一块设不了充电电流的胸牌，仍然应该能报电量。 */
static void apply_config(void)
{
    esp_err_t err = bsp_pmic_set_charge_current(PMIC_CHARGE_CURRENT_MA);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "charge current not set: %s", esp_err_to_name(err));
    }

    err = bsp_pmic_set_key_timing(PMIC_PRESS_ON, PMIC_PRESS_OFF);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "key timing not set: %s", esp_err_to_name(err));
    }

    err = bsp_pmic_set_battery_protection(PMIC_WARN_PERCENT, PMIC_SHUTDOWN_PERCENT);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "battery protection not armed: %s", esp_err_to_name(err));
    }

    /* 读回来而不是相信写进去了：这些寄存器能扛过一次断电，所以这里对不上就是
       「我们设成功了」和「它本来就是这样」的区别，调试阶段值得看见。 */
    ESP_LOGI(TAG, "charge current limit reads back as %d mA",
             bsp_pmic_get_charge_current());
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

    apply_config();

    /* 加锁存，这样警告只在往下掉的时候发一次，而不是每次轮询发一次。电量回升过阈值
       后复位，所以之后再拔掉充电器还会再警告。 */
    bool warned = false;
    uint32_t since_log = PMIC_LOG_PERIOD_MS;   /* 让第一个采样就打日志 */

    /* 上一次的充电器状态，用于边沿检测。用第一次真实读数来播种而不是给个猜的初值，
       这样开机不会凭空造出一次跳变——所以才有单独那个「读过一次了吗」的标志，而不是
       直接给初值。 */
    bool had_charge_state = false;
    app_charging_t last_charge = { 0 };

    while (true) {
        bsp_pmic_status_t st;
        esp_err_t err = bsp_pmic_get_status(&st);
        if (err != ESP_OK) {
            /* 一次读失败是总线打了个嗝；屏幕的触摸控制器和另外四个器件共用这条总线。
               跳过这个采样。 */
            ESP_LOGW(TAG, "status read failed: %s", esp_err_to_name(err));
            vTaskDelay(pdMS_TO_TICKS(PMIC_POLL_MS));
            continue;
        }

        /* 通道 2：充电器来了或走了。边沿触发，所以 UI 每次插拔被告知一次，而不是每次
           轮询被告知一次。两个字段都要比，因为它们回答不同的问题——充满的电池插着 USB
           是 usb_present 为真、charging 为假，那值得画一个不同的图标。

           把栈上局部变量的地址投出去是安全的：esp_event_post 会把 data_size 个字节
           拷进 loop 的队列里。 */
        const app_charging_t chg = {
            .usb_present = st.vbus_present,
            .charging    = st.charging,
        };
        if (!had_charge_state) {
            /* 第一次读数：拿它当基线并且广播出去，这样带着线开机的胸牌也能显示
               充电图标。 */
            had_charge_state = true;
            last_charge      = chg;
            app_event_post(APP_EVT_CHARGING_CHANGED, &chg, sizeof(chg));
        } else if (chg.usb_present != last_charge.usb_present ||
                   chg.charging    != last_charge.charging) {
            last_charge = chg;
            ESP_LOGI(TAG, "charger %s, %s",
                     chg.usb_present ? "in" : "out",
                     chg.charging ? "charging" : "not charging");
            app_event_post(APP_EVT_CHARGING_CHANGED, &chg, sizeof(chg));
        }

        /* 通道 3：状态栏要画的那个数字。即使是 -1（没装电池、只靠 USB 跑）也发布：
           那是 UI 需要和「还没读到」区分开的真实状态，在这里咽掉它会让消费者永远
           等一个不会来的值。 */
        const app_battery_t batt = {
            .percent      = st.battery_percent,
            .timestamp_ms = (uint32_t)(esp_timer_get_time() / 1000),
        };
        app_snapshot_battery_publish(&batt);

        if (st.battery_percent >= 0) {
            /* 通道 2：那条离散的警告。充电时不发——电量正在往上走，而插着线弹一个
               「电量低」是噪音。 */
            if (!st.charging && st.battery_percent <= PMIC_WARN_PERCENT) {
                if (!warned) {
                    warned = true;
                    ESP_LOGW(TAG, "battery low: %d%%", st.battery_percent);
                    app_event_post(APP_EVT_LOW_BATTERY, NULL, 0);
                }
            } else if (st.battery_percent > PMIC_WARN_PERCENT) {
                warned = false;
            }
        }

#if PMIC_LOG_PERIOD_MS
        since_log += PMIC_POLL_MS;
        if (since_log >= PMIC_LOG_PERIOD_MS) {
            since_log = 0;
            ESP_LOGI(TAG, "batt %d%% %dmV %s | vbus %s | %s",
                     st.battery_percent, st.battery_mv,
                     st.battery_connected ? "connected" : "absent",
                     st.vbus_present ? "in" : "out",
                     bsp_pmic_charge_state_str(st.charge_state));
        }
#else
        (void)since_log;
#endif

        vTaskDelay(pdMS_TO_TICKS(PMIC_POLL_MS));
    }
}

void task_pmic_start(void)
{
    /* 优先级 4，和其他业务任务一致：高于 idle，低于 LVGL adapter。大部分时间阻塞在
       5 s 的延时上，所以栈只按 I2C 路径和那条日志的需要给。 */
    xTaskCreate(pmic_task, "pmic", 3072, NULL, 4, NULL);
}
