#include "codex_usage_controller.h"
#include "ui_metrics.h"

#include <stddef.h>
#include <string.h>

#include "codex_usage_view.h"
#include "lv_lib_pm.h"

static lv_obj_t *s_face;
static app_ui_codex_usage_state_t s_state;
static bool s_rendered;
static bool s_exit_navigation_requested;

static void post(app_ui_command_type_t type)
{
    app_ui_command_t command =
        APP_UI_COMMAND_INITIALIZER(APP_ID_CODEX_USAGE, type);
    (void)app_ui_command_post(&command);
}

static void gesture(ui_gesture_t direction, void *context)
{
    (void)context;
    if (direction == UI_GESTURE_LEFT) {
        post(APP_UI_CMD_CODEX_USAGE_NEXT_PAGE);
    } else if (direction == UI_GESTURE_RIGHT) {
        post(APP_UI_CMD_CODEX_USAGE_PREVIOUS_PAGE);
    }
}

static void refresh(void *context)
{
    (void)context;
    post(APP_UI_CMD_CODEX_USAGE_REFRESH);
}

static void hold_begin(void *context)
{
    (void)context;
    post(APP_UI_CMD_HOLD_BEGIN);
}

static void hold_release(void *context)
{
    (void)context;
    post(APP_UI_CMD_HOLD_RELEASE);
}

static void hold_cancel(void *context)
{
    (void)context;
    post(APP_UI_CMD_HOLD_CANCEL);
}

static const codex_usage_view_callbacks_t s_callbacks = {
    .gesture = gesture,
    .refresh = refresh,
    .hold_begin = hold_begin,
    .hold_release = hold_release,
    .hold_cancel = hold_cancel,
};

static void render(void)
{
    if (s_face == NULL) return;
    codex_usage_view_stop();
    lv_obj_clean(s_face);
    (void)codex_usage_view_render(s_face, &s_state, &s_callbacks);
    codex_usage_view_set_hold_progress(
        s_state.hold_active != 0U, s_state.hold_percent);
    s_rendered = true;
}

void codex_usage_controller_build(lv_obj_t *screen)
{
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    s_face = lv_obj_create(screen);
    const int32_t safe_size = ui_metrics_round_safe_size();
    lv_obj_set_size(s_face, safe_size, safe_size);
    lv_obj_center(s_face);
    lv_obj_remove_flag(s_face, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_face, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(s_face, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_face, lv_color_hex(0x10162A), 0);
    lv_obj_set_style_bg_opa(s_face, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_face, 0, 0);
    lv_obj_set_style_pad_all(s_face, 0, 0);
    s_rendered = false;
    s_exit_navigation_requested = false;
}

void codex_usage_controller_destroy(void)
{
    s_face = NULL;
    s_rendered = false;
    s_exit_navigation_requested = false;
}
void codex_usage_controller_enter(void)
{
    s_exit_navigation_requested = false;
    post(APP_UI_CMD_REQUEST_STATE);
}
void codex_usage_controller_leave(void)
{
    post(APP_UI_CMD_HOLD_CANCEL);
    codex_usage_view_stop();
}

void codex_usage_controller_state(const app_ui_msg_t *message)
{
    if (message == NULL || message->type != APP_UI_STATE_CODEX_USAGE) return;
    const app_ui_codex_usage_state_t next =
        message->payload.codex_usage;
    if (next.exit_requested != 0U) {
        if (!s_exit_navigation_requested) {
            const esp_err_t result = lv_lib_pm_pop_ex(
                LV_LIB_PM_TRANSITION_RIGHT);
            s_exit_navigation_requested = result == ESP_OK;
            if (result == ESP_ERR_NOT_FOUND) {
                s_exit_navigation_requested =
                    lv_lib_pm_goto_root_ex(
                        "wallpaper", LV_LIB_PM_TRANSITION_RIGHT) == ESP_OK;
            }
        }
        return;
    }
    s_exit_navigation_requested = false;
    const bool content_changed =
        !s_rendered ||
        next.session_percent != s_state.session_percent ||
        next.weekly_percent != s_state.weekly_percent ||
        next.cached_age_seconds != s_state.cached_age_seconds ||
        next.status != s_state.status ||
        next.page != s_state.page ||
        next.has_today != s_state.has_today ||
        strcmp(next.plan, s_state.plan) != 0 ||
        strcmp(next.token_text, s_state.token_text) != 0;
    s_state = next;
    if (content_changed) {
        render();
    } else {
        codex_usage_view_set_hold_progress(
            s_state.hold_active != 0U, s_state.hold_percent);
    }
}

bool codex_usage_controller_render_icon(lv_obj_t *parent)
{
    return codex_usage_view_render_icon(parent);
}
