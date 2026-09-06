#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "tasks/task_wallpaper.h"

typedef bool (*wallpaper_projection_slot_at_fn)(
    void *context, uint16_t index, app_ui_wallpaper_slot_t *slot);

typedef struct {
    uint32_t catalog_revision;
    uint16_t total_count;
    uint16_t custom_capacity;
    void *context;
    wallpaper_projection_slot_at_fn slot_at;
} wallpaper_projection_catalog_view_t;

bool wallpaper_projection_normalize(
    const wallpaper_projection_catalog_view_t *catalog,
    const task_wallpaper_worker_command_t *command,
    task_wallpaper_normalized_projection_result_t *result);
