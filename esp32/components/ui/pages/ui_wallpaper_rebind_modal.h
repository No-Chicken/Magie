#pragma once

#include <stdbool.h>

#include "app_events.h"

#ifdef __cplusplus
extern "C" {
#endif

void ui_wallpaper_rebind_modal_state(const app_ui_msg_t *message);
void ui_wallpaper_rebind_modal_reset(void);
bool ui_wallpaper_rebind_modal_visible(void);

#ifdef __cplusplus
}
#endif
