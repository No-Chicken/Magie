#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "app_events.h"
#include "codex_usage_state.h"

typedef struct {
    codex_usage_state_t state;
    codex_usage_snapshot_t snapshot;
    size_t demo_index;
    uint32_t sequence;
    bool dirty;
    bool exit_requested;
} task_codex_usage_t;

void task_codex_usage_init(task_codex_usage_t *task, uint64_t now_ms);
bool task_codex_usage_tick(task_codex_usage_t *task, uint64_t now_ms);
bool task_codex_usage_handle_command(task_codex_usage_t *task,
                                     const app_ui_command_t *command,
                                     uint64_t now_ms);
bool task_codex_usage_take_state(task_codex_usage_t *task, uint64_t now_ms,
                                 app_ui_msg_t *message);
