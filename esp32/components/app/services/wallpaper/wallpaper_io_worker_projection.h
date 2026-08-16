#pragma once

#include <stdbool.h>

#include "wallpaper_projection_normalizer.h"

bool wallpaper_io_worker_projection_build_result(
    const wallpaper_projection_catalog_view_t *catalog,
    const task_wallpaper_worker_command_t *command,
    task_wallpaper_worker_result_t *result);
