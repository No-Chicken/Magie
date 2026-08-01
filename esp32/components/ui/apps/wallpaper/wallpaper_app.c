#include "wallpaper_app.h"

#include "wallpaper_controller.h"

static const lv_lib_pm_page_t s_page = {
    .name = "wallpaper",
    .build = wallpaper_controller_build,
    .destroy = wallpaper_controller_destroy,
    .on_enter = wallpaper_controller_enter,
    .on_leave = wallpaper_controller_leave,
};

const ui_app_descriptor_t wallpaper_app = {
    .app_id = APP_ID_WALLPAPER,
    .display_name = "Wallpaper",
    .page = &s_page,
    .render_launcher_icon = wallpaper_controller_render_icon,
    .on_state = wallpaper_controller_state,
};
