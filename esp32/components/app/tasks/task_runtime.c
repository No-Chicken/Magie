#include "task_runtime.h"

#include <stdbool.h>
#include <stdint.h>

#include "app_events.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "task_codex_usage.h"
#include "task_pomodoro.h"
#include "task_wallpaper.h"
#include "task_weather.h"
#include "wallpaper_io_worker.h"

#define TASK_RUNTIME_PERIOD_MS 20U
#define TASK_RUNTIME_COMMAND_CAPACITY 16U
#define TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK 2U
#define TASK_RUNTIME_STACK_BYTES 6144U
#define TASK_RUNTIME_PRIORITY 4U

static QueueHandle_t s_command_queue;
static TaskHandle_t s_runtime_task_handle;
static bool s_started;
static bool s_command_handler_registered;
static bool s_wallpaper_worker_started;
static task_weather_t s_weather;
static task_pomodoro_t s_pomodoro;
static task_codex_usage_t s_codex_usage;
static task_wallpaper_t s_wallpaper;

static uint64_t runtime_now_ms(void)
{
    return (uint64_t)esp_timer_get_time() / 1000U;
}

static void command_event_handler(void *arg, esp_event_base_t base,
                                  int32_t id, void *data)
{
    (void)arg;
    if (base != APP_EVENTS || id != APP_EVT_UI_COMMAND ||
        data == NULL || s_command_queue == NULL) {
        return;
    }
    const app_ui_command_t *command = data;
    (void)xQueueSend(s_command_queue, command, 0);
}

static void handle_command(const app_ui_command_t *command, uint64_t now_ms)
{
    if (command->app_id == APP_ID_WEATHER) {
        (void)task_weather_handle_command(&s_weather, command, now_ms);
    } else if (command->app_id == APP_ID_POMODORO) {
        (void)task_pomodoro_handle_command(&s_pomodoro, command, now_ms);
    } else if (command->app_id == APP_ID_CODEX_USAGE) {
        (void)task_codex_usage_handle_command(
            &s_codex_usage, command, now_ms);
    } else if (command->app_id == APP_ID_WALLPAPER) {
        (void)task_wallpaper_handle_command(&s_wallpaper, command, now_ms);
    }
}

static void publish_states(uint64_t now_ms)
{
    app_ui_msg_t message;
    if (task_weather_take_state(&s_weather, now_ms, &message) &&
        app_ui_post(&message) != ESP_OK) {
        s_weather.dirty = true;
    }
    if (task_pomodoro_take_state(&s_pomodoro, now_ms, &message) &&
        app_ui_post(&message) != ESP_OK) {
        s_pomodoro.dirty = true;
    }
    if (task_codex_usage_take_state(
            &s_codex_usage, now_ms, &message) &&
        app_ui_post(&message) != ESP_OK) {
        s_codex_usage.dirty = true;
    }
    if (task_wallpaper_take_state(&s_wallpaper, now_ms, &message) &&
        app_ui_post(&message) != ESP_OK) {
        s_wallpaper.dirty = true;
    }
}

static void runtime_task(void *arg)
{
    (void)arg;
    uint64_t now_ms = runtime_now_ms();
    const weather_random_source_t random = {
        .next_u32 = weather_random_esp32_next,
        .context = NULL,
    };
    task_weather_init(&s_weather, random);
    task_pomodoro_init(&s_pomodoro, now_ms);
    task_codex_usage_init(&s_codex_usage, now_ms);

    for (;;) {
        app_ui_command_t command;
        now_ms = runtime_now_ms();
        while (xQueueReceive(s_command_queue, &command, 0) == pdTRUE) {
            handle_command(&command, now_ms);
        }
        (void)task_weather_tick(&s_weather, now_ms);
        (void)task_pomodoro_tick(&s_pomodoro, now_ms);
        (void)task_codex_usage_tick(&s_codex_usage, now_ms);
        (void)task_wallpaper_tick(&s_wallpaper, now_ms);
        publish_states(now_ms);
        vTaskDelay(pdMS_TO_TICKS(TASK_RUNTIME_PERIOD_MS));
    }
}

static esp_err_t rollback_runtime_start(void)
{
    if (s_command_handler_registered) {
        const esp_err_t error = esp_event_handler_unregister(
            APP_EVENTS, APP_EVT_UI_COMMAND,
            command_event_handler);
        if (error != ESP_OK) {
            return error;
        }
        s_command_handler_registered = false;
    }
    if (s_runtime_task_handle != NULL) {
        vTaskDelete(s_runtime_task_handle);
        s_runtime_task_handle = NULL;
    }
    if (s_command_queue != NULL) {
        vQueueDelete(s_command_queue);
        s_command_queue = NULL;
    }
    esp_err_t stop_error = ESP_OK;
    if (s_wallpaper_worker_started) {
        stop_error = wallpaper_io_worker_stop();
        if (stop_error == ESP_OK) {
            s_wallpaper_worker_started = false;
        }
    }
    return stop_error;
}

esp_err_t task_runtime_start(bool persistence_available)
{
    if (s_started) {
        return ESP_OK;
    }
    if (s_command_handler_registered ||
        s_command_queue != NULL ||
        s_runtime_task_handle != NULL ||
        s_wallpaper_worker_started) {
        const esp_err_t rollback_error =
            rollback_runtime_start();
        if (rollback_error != ESP_OK) {
            return rollback_error;
        }
    }
    task_wallpaper_init(&s_wallpaper);
    (void)task_wallpaper_configure_result_drain_limit(
        &s_wallpaper, TASK_RUNTIME_WALLPAPER_RESULTS_PER_TICK);
    s_command_queue = xQueueCreate(
        TASK_RUNTIME_COMMAND_CAPACITY, sizeof(app_ui_command_t));
    if (s_command_queue == NULL) {
        const esp_err_t rollback_error =
            rollback_runtime_start();
        return rollback_error == ESP_OK
                   ? ESP_ERR_NO_MEM : rollback_error;
    }
    esp_err_t error = app_event_handler_register(
        APP_EVT_UI_COMMAND, command_event_handler, NULL);
    if (error != ESP_OK) {
        const esp_err_t rollback_error =
            rollback_runtime_start();
        return rollback_error == ESP_OK
                   ? error : rollback_error;
    }
    s_command_handler_registered = true;
    if (xTaskCreate(runtime_task, "business_runtime",
                    TASK_RUNTIME_STACK_BYTES, NULL,
                    TASK_RUNTIME_PRIORITY,
                    &s_runtime_task_handle) != pdPASS) {
        const esp_err_t rollback_error =
            rollback_runtime_start();
        return rollback_error == ESP_OK
                   ? ESP_ERR_NO_MEM : rollback_error;
    }
    error = wallpaper_io_worker_start(
        &s_wallpaper, persistence_available);
    if (error != ESP_OK) {
        const esp_err_t rollback_error =
            rollback_runtime_start();
        return rollback_error == ESP_OK
                   ? error : rollback_error;
    }
    s_wallpaper_worker_started = true;
    s_started = true;
    return ESP_OK;
}
