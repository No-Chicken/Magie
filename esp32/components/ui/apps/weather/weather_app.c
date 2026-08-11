#include "weather_app.h"

#include "weather_controller.h"

static const lv_lib_pm_page_t s_page = {
    .name = "weather",
    .build = weather_controller_build,
    .destroy = weather_controller_destroy,
};

const ui_app_descriptor_t weather_app = {
    .app_id = APP_ID_WEATHER,
    .display_name = "Weather",
    .page = &s_page,
    .render_launcher_icon = weather_controller_render_icon,
    .on_state = weather_controller_state,
    .activate = weather_controller_enter,
    .deactivate = weather_controller_leave,
};
