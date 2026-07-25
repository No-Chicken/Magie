#include "pomodoro_controller.h"

#include <stddef.h>

#include "lv_lib_pm.h"
#include "pomodoro_view.h"

static lv_obj_t *s_face;
static app_ui_pomodoro_state_t s_state;
static bool s_settings_open;
static bool s_rendered;
static void render_with_callbacks(void);
static void render_async(void *context);

static void post(app_ui_command_type_t type)
{
    app_ui_command_t command =
        APP_UI_COMMAND_INITIALIZER(APP_ID_POMODORO, type);
    (void)app_ui_command_post(&command);
}

static void toggle(void *context)
{
    (void)context;
    post(s_state.running ? APP_UI_CMD_POMODORO_PAUSE
                         : APP_UI_CMD_POMODORO_START);
}

static void reset(void *context)
{
    (void)context;
    post(APP_UI_CMD_POMODORO_RESET);
}

static void settings(bool open, void *context)
{
    (void)context;
    post(APP_UI_CMD_HOLD_CANCEL);
    s_settings_open = open;
    (void)lv_async_call(render_async, NULL);
}

static void duration(uint8_t phase, uint32_t seconds, void *context)
{
    (void)context;
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_POMODORO, APP_UI_CMD_POMODORO_SET_DURATION);
    command.payload.pomodoro_duration.phase = phase;
    command.payload.pomodoro_duration.seconds = seconds;
    (void)app_ui_command_post(&command);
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

static const pomodoro_view_callbacks_t s_callbacks = {
    .toggle = toggle,
    .reset = reset,
    .settings = settings,
    .duration = duration,
    .hold_begin = hold_begin,
    .hold_release = hold_release,
    .hold_cancel = hold_cancel,
};

static void render_with_callbacks(void)
{
    if (s_face == NULL) return;
    pomodoro_view_stop();
    lv_obj_clean(s_face);
    (void)pomodoro_view_render(
        s_face, &s_state, s_settings_open, &s_callbacks);
    pomodoro_view_set_hold_progress(
        s_state.hold_active != 0U, s_state.hold_percent);
    s_rendered = true;
}

static void render_async(void *context)
{
    (void)context;
    if (s_face != NULL && lv_obj_is_valid(s_face)) {
        render_with_callbacks();
    }
}

void pomodoro_controller_build(lv_obj_t *screen)
{
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    s_face = lv_obj_create(screen);
    lv_obj_set_size(s_face, 464, 464);
    lv_obj_center(s_face);
    lv_obj_remove_flag(s_face, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_face, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(s_face, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_face, lv_color_hex(0x17112E), 0);
    lv_obj_set_style_bg_opa(s_face, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_face, 0, 0);
    lv_obj_set_style_pad_all(s_face, 0, 0);
    s_rendered = false;
}

void pomodoro_controller_destroy(void)
{
    post(APP_UI_CMD_HOLD_CANCEL);
    pomodoro_view_stop();
    s_face = NULL;
    s_settings_open = false;
    s_rendered = false;
}

void pomodoro_controller_enter(void) { post(APP_UI_CMD_REQUEST_STATE); }
void pomodoro_controller_leave(void)
{
    post(APP_UI_CMD_HOLD_CANCEL);
    pomodoro_view_stop();
}

void pomodoro_controller_state(const app_ui_msg_t *message)
{
    if (message == NULL || message->type != APP_UI_STATE_POMODORO) return;
    const app_ui_pomodoro_state_t next = message->payload.pomodoro;
    if (next.exit_requested != 0U) {
        (void)pm_goto_direct("launcher");
        return;
    }
    const bool content_changed =
        !s_rendered ||
        next.remaining_seconds != s_state.remaining_seconds ||
        next.duration_seconds != s_state.duration_seconds ||
        next.phase != s_state.phase ||
        next.running != s_state.running ||
        next.focus_ordinal != s_state.focus_ordinal;
    s_state = next;
    if (content_changed) {
        render_with_callbacks();
    } else {
        pomodoro_view_set_hold_progress(
            s_state.hold_active != 0U, s_state.hold_percent);
    }
}

bool pomodoro_controller_render_icon(lv_obj_t *parent)
{
    return pomodoro_view_render_icon(parent);
}
