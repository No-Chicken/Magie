#include "task_demo.h"
#include "app_events.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static void demo_task(void *arg)
{
    (void)arg;
    int32_t counter = 0;
    while (1) {
        app_ui_msg_t msg =
            APP_UI_MSG_INITIALIZER(
                APP_ID_SYSTEM, APP_UI_STATE_DEMO_COUNTER);
        msg.sequence = (uint32_t)counter;
        msg.timestamp_ms =
            (uint64_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
        msg.payload.demo_counter.counter = counter++;
        app_ui_post(&msg);   /* lock-free queue channel */
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

void task_demo_start(void)
{
    xTaskCreate(demo_task, "demo", 3072, NULL, 4, NULL);
}
