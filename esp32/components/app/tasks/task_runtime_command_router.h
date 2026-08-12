#pragma once

#include <stdbool.h>

#include "eebadge/events/ui_command.h"

typedef bool (*task_runtime_command_sink_fn)(
    void *context, const app_ui_command_t *command);
typedef uint64_t (*task_runtime_command_order_fn)(void *context);

typedef struct {
    task_runtime_command_sink_fn normal_enqueue;
    void *normal_context;
    task_runtime_command_sink_fn page_overwrite;
    void *page_context;
    task_runtime_command_sink_fn selection_overwrite;
    void *selection_context;
    task_runtime_command_sink_fn playback_overwrite;
    void *playback_context;
    task_runtime_command_sink_fn playback_stop_overwrite;
    void *playback_stop_context;
    task_runtime_command_sink_fn radio_overwrite;
    void *radio_context;
    task_runtime_command_sink_fn radio_stop_overwrite;
    void *radio_stop_context;
    task_runtime_command_order_fn next_lifecycle_order;
    void *lifecycle_order_context;
} task_runtime_command_sinks_t;

bool task_runtime_route_ui_command(
    const app_ui_command_t *command,
    const task_runtime_command_sinks_t *sinks);

bool task_runtime_command_order_after(uint64_t left, uint64_t right);
