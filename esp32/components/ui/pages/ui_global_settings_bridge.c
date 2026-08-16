#include "ui_global_settings_bridge.h"

#include "wallpaper_controller.h"

static void settings_obscured_changed(bool obscured, void *context)
{
    (void)context;
    if (!wallpaper_controller_visit_active()) {
        return;
    }
    if (obscured) {
        wallpaper_controller_preempt_navigation(
            WALLPAPER_NAV_PREEMPT_SETTINGS);
    }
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

bool ui_global_settings_bridge_prepare_wallpaper_modal(void)
{
    return !wallpaper_controller_visit_active() ||
           wallpaper_controller_prepare_modal_preemption();
}

void ui_global_settings_bridge_set_wallpaper_modal_abort_callback(
    void (*callback)(void *context), void *context)
{
    wallpaper_controller_set_modal_preemption_abort_callback(
        callback, context);
}
