#include "task_runtime_command_router.h"

#include <stddef.h>

bool task_runtime_command_order_after(uint64_t left, uint64_t right)
{
    return (int64_t)(left - right) > 0;
}

static app_ui_command_t ordered_command(
    const app_ui_command_t *command,
    const task_runtime_command_sinks_t *sinks)
{
    app_ui_command_t routed = *command;
    if (sinks->next_lifecycle_order != NULL) {
        const uint64_t order = sinks->next_lifecycle_order(
            sinks->lifecycle_order_context);
        routed.timestamp_ms = order == 0U ? 1U : order;
    }
    return routed;
}

static bool is_dedicated_navigation_type(app_ui_command_type_t type)
{
    return type == APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN ||
           type == APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END ||
           type == APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT ||
           type == APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS;
}

bool task_runtime_route_ui_command(
    const app_ui_command_t *command,
    const task_runtime_command_sinks_t *sinks)
{
    if (command == NULL || sinks == NULL) {
        return false;
    }
    if (is_dedicated_navigation_type(command->type)) {
        return false;
    }
    const bool wallpaper = command->app_id == APP_ID_WALLPAPER;
    const bool page_lifecycle =
        wallpaper &&
        (command->type == APP_UI_CMD_OPEN_APP ||
         command->type == APP_UI_CMD_CLOSE_APP);
    if (page_lifecycle) {
        return sinks->page_overwrite != NULL &&
               sinks->page_overwrite(sinks->page_context, command);
    }
    if (wallpaper && command->type == APP_UI_CMD_WALLPAPER_SELECT) {
        return sinks->selection_overwrite != NULL &&
               sinks->selection_overwrite(
                   sinks->selection_context, command);
    }
    if (wallpaper &&
        command->type == APP_UI_CMD_WALLPAPER_PLAYBACK_STOP) {
        const app_ui_command_t routed = ordered_command(command, sinks);
        return sinks->playback_stop_overwrite != NULL &&
               sinks->playback_stop_overwrite(
                   sinks->playback_stop_context, &routed);
    }
    if (wallpaper &&
        command->type == APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST) {
        const app_ui_command_t routed = ordered_command(command, sinks);
        return sinks->playback_overwrite != NULL &&
               sinks->playback_overwrite(
                   sinks->playback_context, &routed);
    }
    if (wallpaper &&
        command->type == APP_UI_CMD_WALLPAPER_RADIO_STOP) {
        const app_ui_command_t routed = ordered_command(command, sinks);
        return sinks->radio_stop_overwrite != NULL &&
               sinks->radio_stop_overwrite(
                   sinks->radio_stop_context, &routed);
    }
    if (wallpaper &&
        command->type == APP_UI_CMD_WALLPAPER_RADIO_START) {
        const app_ui_command_t routed = ordered_command(command, sinks);
        return sinks->radio_overwrite != NULL &&
               sinks->radio_overwrite(sinks->radio_context, &routed);
    }
    return sinks->normal_enqueue != NULL &&
           sinks->normal_enqueue(sinks->normal_context, command);
}
