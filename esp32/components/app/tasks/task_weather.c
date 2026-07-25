#include "task_weather.h"

#include <stddef.h>
#include <stdio.h>

#include "weather_service_fake.h"

void task_weather_init(task_weather_t *task, uint64_t now_ms)
{
    if (task == NULL) {
        return;
    }
    weather_state_init(&task->state, now_ms);
    task->sequence = 0U;
    task->dirty = true;
    task->active = false;
}

bool task_weather_tick(task_weather_t *task, uint64_t now_ms)
{
    if (task == NULL || !task->active ||
        !weather_state_tick(&task->state, now_ms)) {
        return false;
    }
    task->dirty = true;
    return true;
}

bool task_weather_handle_command(task_weather_t *task,
                                 const app_ui_command_t *command,
                                 uint64_t now_ms)
{
    if (task == NULL || command == NULL ||
        command->app_id != APP_ID_WEATHER) {
        return false;
    }
    bool changed = false;
    if (command->type == APP_UI_CMD_OPEN_APP) {
        task->active = true;
        task->state.rotate_due_ms =
            now_ms + WEATHER_ROTATE_INTERVAL_MS;
        task->dirty = true;
        return true;
    } else if (command->type == APP_UI_CMD_CLOSE_APP) {
        task->active = false;
        return true;
    } else if (command->type == APP_UI_CMD_REQUEST_STATE) {
        task->dirty = true;
        return true;
    } else if (command->type == APP_UI_CMD_WEATHER_NEXT) {
        changed = weather_state_next(&task->state, now_ms);
    } else if (command->type == APP_UI_CMD_WEATHER_PREVIOUS) {
        changed = weather_state_previous(&task->state, now_ms);
    }
    task->dirty = task->dirty || changed;
    return changed;
}

bool task_weather_take_state(task_weather_t *task, uint64_t now_ms,
                             app_ui_msg_t *message)
{
    if (task == NULL || message == NULL || !task->dirty) {
        return false;
    }
    const size_t index = weather_state_scene_index(&task->state);
    const weather_scene_entry_t *entry = weather_scene_at(index);
    weather_snapshot_t snapshot;
    if (entry == NULL || !weather_demo_provider_get(index, &snapshot)) {
        return false;
    }

    *message = (app_ui_msg_t)APP_UI_MSG_INITIALIZER(
        APP_ID_WEATHER, APP_UI_STATE_WEATHER);
    message->sequence = task->sequence++;
    message->timestamp_ms = now_ms;
    message->payload.weather.scene_index = (uint8_t)index;
    message->payload.weather.scene_count = WEATHER_SCENE_COUNT;
    message->payload.weather.icon = (uint8_t)entry->icon;
    message->payload.weather.theme = (uint8_t)entry->theme;
    message->payload.weather.temperature_c = snapshot.temperature;
    message->payload.weather.humidity_percent = snapshot.humidity;
    snprintf(message->payload.weather.name,
             sizeof(message->payload.weather.name), "%s", entry->name);
    snprintf(message->payload.weather.description,
             sizeof(message->payload.weather.description), "%s",
             entry->description);
    snprintf(message->payload.weather.metric,
             sizeof(message->payload.weather.metric), "%s", entry->metric);
    task->dirty = false;
    return true;
}
