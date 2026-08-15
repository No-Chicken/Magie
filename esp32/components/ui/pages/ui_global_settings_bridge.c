#include "ui_global_settings_bridge.h"

#include "wallpaper_controller.h"
#include "wallpaper_root.h"

static void settings_obscured_changed(bool obscured, void *context)
{
    (void)context;
    wallpaper_root_set_settings_obscured(obscured);
    wallpaper_controller_set_settings_obscured(obscured);
}

static const ui_global_settings_sheet_callbacks_t s_callbacks = {
    .obscured_changed = settings_obscured_changed,
    .context = NULL,
};

const ui_global_settings_sheet_callbacks_t *
ui_global_settings_bridge_callbacks(void)
{
    return &s_callbacks;
}
