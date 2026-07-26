#include "task_weather.h"

#include <stddef.h>

#include "weather_content.h"

static void copy_bounded(char *destination, size_t capacity,
                         const char *source)
{
    if (destination == NULL || capacity == 0U) {
        return;
    }
    size_t index = 0U;
    if (source != NULL) {
        while (index + 1U < capacity && source[index] != '\0') {
            destination[index] = source[index];
            ++index;
        }
    }
    destination[index] = '\0';
}

static uint8_t compatibility_scene_from_condition(
    weather_icon_t condition)
{
    switch (condition) {
    case WEATHER_ICON_SUN:
        return 0U;
    case WEATHER_ICON_CLOUD:
        return 1U;
    case WEATHER_ICON_OVERCAST:
        return 2U;
    case WEATHER_ICON_RAIN:
        return 3U;
    case WEATHER_ICON_THUNDER:
        return 4U;
    case WEATHER_ICON_SNOW:
        return 5U;
    case WEATHER_ICON_FOG_HAZE_SAND:
        return 6U;
    case WEATHER_ICON_UNKNOWN:
    default:
        return 7U;
    }
}

void task_weather_init(task_weather_t *task, weather_random_source_t random)
{
    if (task == NULL) {
        return;
    }
    task->state = (weather_state_t){0};
    task->random = random;
    task->sequence = 0U;
    task->dirty = false;
}

bool task_weather_tick(task_weather_t *task, uint64_t now_ms)
{
    (void)task;
    (void)now_ms;
    return false;
}

bool task_weather_handle_command(task_weather_t *task,
                                 const app_ui_command_t *command,
                                 uint64_t now_ms)
{
    if (task == NULL || command == NULL ||
        command->app_id != APP_ID_WEATHER) {
        return false;
    }
    (void)now_ms;
    if (command->type == APP_UI_CMD_OPEN_APP) {
        if (weather_state_is_open(&task->state)) {
            return false;
        }
        weather_snapshot_t snapshot;
        const bool fetched =
            weather_random_provider_fetch(&task->random, &snapshot);
        weather_state_open(&task->state, fetched ? &snapshot : NULL);
        task->dirty = true;
        return true;
    } else if (command->type == APP_UI_CMD_CLOSE_APP) {
        if (!weather_state_is_open(&task->state)) {
            return false;
        }
        weather_state_close(&task->state);
        task->dirty = false;
        return true;
    } else if (command->type == APP_UI_CMD_REQUEST_STATE) {
        if (!weather_state_is_open(&task->state)) {
            return false;
        }
        task->dirty = true;
        return true;
    }
    return false;
}

bool task_weather_take_state(task_weather_t *task, uint64_t now_ms,
                             app_ui_msg_t *message)
{
    if (task == NULL || message == NULL || !task->dirty ||
        !weather_state_is_open(&task->state)) {
        return false;
    }
    const weather_snapshot_t *snapshot =
        weather_state_snapshot(&task->state);
    const weather_icon_t condition =
        weather_icon_from_snapshot(snapshot);

    *message = (app_ui_msg_t)APP_UI_MSG_INITIALIZER(
        APP_ID_WEATHER, APP_UI_STATE_WEATHER);
    message->sequence = task->sequence++;
    message->timestamp_ms = now_ms;
    message->payload.weather.condition = (uint8_t)condition;
    message->payload.weather.scene_index =
        compatibility_scene_from_condition(condition);
    message->payload.weather.scene_count = 8U;
    message->payload.weather.icon = (uint8_t)condition;
    message->payload.weather.theme =
        (uint8_t)weather_theme_from_icon(condition);
    message->payload.weather.status = snapshot != NULL
                                          ? APP_UI_WEATHER_STATUS_READY
                                          : APP_UI_WEATHER_STATUS_ERROR;
    if (snapshot == NULL) {
        copy_bounded(message->payload.weather.name,
                     sizeof(message->payload.weather.name),
                     "Weather unavailable");
        task->dirty = false;
        return true;
    }
    message->payload.weather.temperature_c = snapshot->temperature;
    message->payload.weather.humidity_percent =
        snapshot->has_humidity ? snapshot->humidity : 0U;
    copy_bounded(message->payload.weather.name,
                 sizeof(message->payload.weather.name),
                 snapshot->weather);
    copy_bounded(message->payload.weather.description,
                 sizeof(message->payload.weather.description),
                 snapshot->city);
    copy_bounded(message->payload.weather.metric,
                 sizeof(message->payload.weather.metric),
                 snapshot->report_time);
    task->dirty = false;
    return true;
}
