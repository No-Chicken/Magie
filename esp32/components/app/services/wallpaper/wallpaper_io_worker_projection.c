#include "wallpaper_io_worker_projection.h"

#include <string.h>

bool wallpaper_io_worker_projection_build_result(
    const wallpaper_projection_catalog_view_t *catalog,
    const task_wallpaper_worker_command_t *command,
    task_wallpaper_worker_result_t *result)
{
    if (catalog == NULL || command == NULL || result == NULL) {
        return false;
    }
    memset(result, 0, sizeof(*result));
    result->catalog_epoch = command->catalog_epoch;
    result->type = TASK_WALLPAPER_RESULT_CATALOG;
    return wallpaper_projection_normalize(
        catalog, command, &result->payload.normalized_projection);
}
