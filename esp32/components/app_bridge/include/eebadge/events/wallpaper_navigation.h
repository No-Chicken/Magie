#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "eebadge/events/ui_command.h"

#ifdef __cplusplus
extern "C" {
#endif

uint32_t app_wallpaper_navigation_payload_digest(
    const app_ui_wallpaper_navigation_command_t *payload);
bool app_wallpaper_navigation_command_payload_valid(
    const app_ui_wallpaper_navigation_command_t *payload);

#ifdef __cplusplus
}
#endif
