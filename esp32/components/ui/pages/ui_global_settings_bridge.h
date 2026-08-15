#pragma once

#include "ui_global_settings_sheet.h"

#ifdef __cplusplus
extern "C" {
#endif

const ui_global_settings_sheet_callbacks_t *
ui_global_settings_bridge_callbacks(void);
bool ui_global_settings_bridge_prepare_wallpaper_modal(void);

#ifdef __cplusplus
}
#endif
