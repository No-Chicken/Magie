#include "codex_usage_app.h"
#include "codex_usage_controller.h"

static const lv_lib_pm_page_t s_page = {
    .name = "codex_usage",
    .build = codex_usage_controller_build,
    .destroy = codex_usage_controller_destroy,
};

const ui_app_descriptor_t codex_usage_app = {
    .app_id = APP_ID_CODEX_USAGE,
    .display_name = "Codex Usage",
    .page = &s_page,
    .render_launcher_icon = codex_usage_controller_render_icon,
    .on_state = codex_usage_controller_state,
    .activate = codex_usage_controller_enter,
    .deactivate = codex_usage_controller_leave,
};
