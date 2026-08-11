#include "pomodoro_app.h"
#include "pomodoro_controller.h"

static const lv_lib_pm_page_t s_page = {
    .name = "pomodoro",
    .build = pomodoro_controller_build,
    .destroy = pomodoro_controller_destroy,
};

const ui_app_descriptor_t pomodoro_app = {
    .app_id = APP_ID_POMODORO,
    .display_name = "Pomodoro",
    .page = &s_page,
    .render_launcher_icon = pomodoro_controller_render_icon,
    .on_state = pomodoro_controller_state,
    .activate = pomodoro_controller_enter,
    .deactivate = pomodoro_controller_leave,
};
