#include "task_demo.h"
#include "app_events.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static void demo_task(void *arg)
{
    (void)arg;
    int32_t counter = 0;
    while (1) {
        app_ui_msg_t msg = { .counter = counter++ };
        app_ui_post(&msg);   /* lock-free queue channel */
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

void task_demo_start(void)
{
    xTaskCreate(demo_task, "demo", 3072, NULL, 4, NULL);
}
