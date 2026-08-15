#pragma once

#include "ui_global_settings_sheet.h"

#ifdef __cplusplus
extern "C" {
#endif

const ui_global_settings_sheet_callbacks_t *
ui_global_settings_bridge_callbacks(void);
bool ui_global_settings_bridge_prepare_wallpaper_modal(void);
void ui_global_settings_bridge_set_wallpaper_modal_abort_callback(
    void (*callback)(void *context), void *context);

#ifdef __cplusplus
}
#endif
