#include "task_menu_runtime.h"
#include "task_weather.h"
#include "task_pomodoro.h"
#include "task_codex_usage.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static QueueHandle_t s_commands;
static TaskHandle_t s_task;
static task_weather_t s_weather;
static task_pomodoro_t s_pomodoro;
static task_codex_usage_t s_codex;

static void event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base != APP_EVENTS || id != APP_EVT_UI_COMMAND || !data ||
        !s_commands) {
        return;
    }
    const app_ui_command_t *c = data;
    if (c->app_id == APP_ID_WEATHER || c->app_id == APP_ID_POMODORO ||
        c->app_id == APP_ID_CODEX_USAGE) {
        (void)xQueueSend(s_commands, c, portMAX_DELAY);
    }
}

static void run(void *arg)
{
    (void)arg;
    TickType_t tick = xTaskGetTickCount();
    for (;;) {
        uint64_t now = (uint64_t)esp_timer_get_time() / 1000;
        app_ui_command_t c;
        for (unsigned i = 0;
             i < 16 && xQueueReceive(s_commands, &c, 0) == pdTRUE; i++) {
            task_weather_handle_command(&s_weather, &c, now);
            task_pomodoro_handle_command(&s_pomodoro, &c, now);
            task_codex_usage_handle_command(&s_codex, &c, now);
        }
        task_weather_tick(&s_weather, now);
        task_pomodoro_tick(&s_pomodoro, now);
        task_codex_usage_tick(&s_codex, now);
        app_ui_msg_t m;
        if (task_weather_take_state(&s_weather, now, &m) &&
            app_ui_post(&m) != ESP_OK) {
            s_weather.dirty = true;
        }
        if (task_pomodoro_take_state(&s_pomodoro, now, &m) &&
            app_ui_post(&m) != ESP_OK) {
            s_pomodoro.dirty = true;
        }
        if (task_codex_usage_take_state(&s_codex, now, &m) &&
            app_ui_post(&m) != ESP_OK) {
            s_codex.dirty = true;
        }
        vTaskDelayUntil(&tick, pdMS_TO_TICKS(20));
    }
}

esp_err_t task_menu_runtime_start(void)
{
    if (s_task) {
        return ESP_OK;
    }
    s_commands = xQueueCreate(16, sizeof(app_ui_command_t));
    if (!s_commands) {
        return ESP_ERR_NO_MEM;
    }
    uint64_t now = (uint64_t)esp_timer_get_time() / 1000;
    task_weather_init(&s_weather, (weather_random_source_t){
                                      .next_u32 = weather_random_esp32_next});
    task_pomodoro_init(&s_pomodoro, now);
    task_codex_usage_init(&s_codex, now);
    if (xTaskCreate(run, "menu_runtime", 4096, NULL, 4, &s_task) != pdPASS) {
        vQueueDelete(s_commands);
        s_commands = NULL;
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = app_event_handler_register(APP_EVT_UI_COMMAND, event, NULL);
    if (err != ESP_OK) {
        vTaskDelete(s_task);
        s_task = NULL;
        vQueueDelete(s_commands);
        s_commands = NULL;
    }
    return err;
}
