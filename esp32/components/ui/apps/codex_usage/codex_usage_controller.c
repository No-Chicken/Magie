#include "codex_usage_controller.h"

#include <stddef.h>

#include "codex_usage_view.h"
#include "lv_lib_pm.h"

static lv_obj_t *s_face;
static app_ui_codex_usage_state_t s_state;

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

static void close(void *context)
{
    (void)context;
    (void)pm_goto("launcher");
}

static const codex_usage_view_callbacks_t s_callbacks = {
    .gesture = gesture,
    .refresh = refresh,
    .close = close,
};

static void render(void)
{
    if (s_face == NULL) return;
    lv_obj_clean(s_face);
    (void)codex_usage_view_render(s_face, &s_state, &s_callbacks);
}

void codex_usage_controller_build(lv_obj_t *screen)
{
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    s_face = lv_obj_create(screen);
    lv_obj_set_size(s_face, 464, 464);
    lv_obj_center(s_face);
    lv_obj_remove_flag(s_face, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_face, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(s_face, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_face, lv_color_hex(0x10162A), 0);
    lv_obj_set_style_bg_opa(s_face, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_face, 0, 0);
    lv_obj_set_style_pad_all(s_face, 0, 0);
}

void codex_usage_controller_destroy(void) { s_face = NULL; }
void codex_usage_controller_enter(void) { post(APP_UI_CMD_REQUEST_STATE); }
void codex_usage_controller_leave(void) {}

void codex_usage_controller_state(const app_ui_msg_t *message)
{
    if (message == NULL || message->type != APP_UI_STATE_CODEX_USAGE) return;
    s_state = message->payload.codex_usage;
    render();
}

bool codex_usage_controller_render_icon(lv_obj_t *parent)
{
    return codex_usage_view_render_icon(parent);
}
