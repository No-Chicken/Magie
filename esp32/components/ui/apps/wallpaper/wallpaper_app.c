#include "wallpaper_app.h"

#include "wallpaper_controller.h"
#include "wallpaper_root.h"
#include "wallpaper_runtime.h"

static const lv_lib_pm_page_t s_page = {
    .name = "wallpaper_manage",
    .build = wallpaper_controller_build,
    .destroy = wallpaper_controller_destroy,
};

void wallpaper_app_state(const app_ui_msg_t *message)
{
    if (!wallpaper_app_state_valid(message)) {
        return;
    }
    wallpaper_runtime_t *runtime = wallpaper_runtime_shared();
    wallpaper_runtime_snapshot_t snapshot = {0};
    if (!wallpaper_runtime_snapshot(runtime, &snapshot)) {
        (void)wallpaper_runtime_init(runtime, NULL);
    }
    wallpaper_runtime_state(runtime, message);
    wallpaper_root_state_applied();
}

const ui_app_descriptor_t wallpaper_app = {
    .app_id = APP_ID_WALLPAPER,
    .display_name = "Wallpaper",
    .page = &s_page,
    .render_launcher_icon = wallpaper_controller_render_icon,
    .on_state = wallpaper_controller_state,
    .activate = wallpaper_controller_enter,
    .deactivate = wallpaper_controller_leave,
};
