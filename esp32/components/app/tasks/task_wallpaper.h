#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "app_events.h"
#include "wallpaper_state.h"

typedef struct {
    wallpaper_state_t state;
    uint64_t hold_started_ms;
    uint32_t sequence;
    bool dirty;
    bool exit_requested;
} task_wallpaper_t;

void task_wallpaper_init(task_wallpaper_t *task);
bool task_wallpaper_tick(task_wallpaper_t *task, uint64_t now_ms);
bool task_wallpaper_handle_command(task_wallpaper_t *task,
                                   const app_ui_command_t *command,
                                   uint64_t now_ms);
bool task_wallpaper_take_state(task_wallpaper_t *task, uint64_t now_ms,
                               app_ui_msg_t *message);
