#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "app_bridge.h"
#include "pomodoro_state.h"

typedef struct {
    pomodoro_state_t state;
    uint32_t sequence;
    bool dirty;
    bool exit_requested;
} task_pomodoro_t;

void task_pomodoro_init(task_pomodoro_t *task, uint64_t now_ms);
bool task_pomodoro_tick(task_pomodoro_t *task, uint64_t now_ms);
bool task_pomodoro_handle_command(task_pomodoro_t *task,
                                  const app_ui_command_t *command,
                                  uint64_t now_ms);
bool task_pomodoro_take_state(task_pomodoro_t *task, uint64_t now_ms,
                              app_ui_msg_t *message);
