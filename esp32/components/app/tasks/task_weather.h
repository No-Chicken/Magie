#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "app_bridge.h"
#include "weather_service_random.h"
#include "weather_state.h"

typedef struct {
    weather_state_t state;
    weather_random_source_t random;
    uint32_t sequence;
    bool dirty;
    bool exit_requested;
} task_weather_t;

void task_weather_init(task_weather_t *task, weather_random_source_t random);
bool task_weather_tick(task_weather_t *task, uint64_t now_ms);
bool task_weather_handle_command(task_weather_t *task,
                                 const app_ui_command_t *command,
                                 uint64_t now_ms);
bool task_weather_take_state(task_weather_t *task, uint64_t now_ms,
                             app_ui_msg_t *message);
