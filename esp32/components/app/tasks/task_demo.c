#include "task_demo.h"
#include "app_events.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/*
 * 假电量数据源。
 *
 * AXP2101 PMIC 的驱动还没有做（board.h 里只有 I2C 地址），所以这里先产生一条
 * 缓慢变化的曲线，让 UI 侧的整条数据通路（队列 -> ui_poll_timer -> 页面
 * setter）是真的在跑，而不是留一段等驱动才能验证的死代码。等 PMIC 驱动就位，
 * 把这个任务换成真实读数即可，UI 侧一行都不用改。
 */
#define BATTERY_MIN   (20)
#define BATTERY_MAX   (100)

static void demo_task(void *arg)
{
    (void)arg;
    int32_t percent = BATTERY_MAX;
    int32_t step    = -1;
    while (1) {
        app_ui_msg_t msg = { .battery_percent = percent };
        app_ui_post(&msg);              /* lock-free queue channel */

        percent += step;
        if (percent <= BATTERY_MIN) {
            step = 1;                   /* 往回涨，模拟充电 */
        } else if (percent >= BATTERY_MAX) {
            step = -1;
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

void task_demo_start(void)
{
    xTaskCreate(demo_task, "demo", 3072, NULL, 4, NULL);
}
