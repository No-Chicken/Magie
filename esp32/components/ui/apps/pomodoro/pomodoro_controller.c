#include "pomodoro_controller.h"
#include "ui_metrics.h"

#include <stddef.h>

#include "lv_lib_pm.h"
#include "pomodoro_view.h"

static lv_obj_t *s_face;
static app_ui_pomodoro_state_t s_state;
static pomodoro_view_t s_view;
static bool s_view_created;
static bool s_exit_handled;

static void destroy_owned_face(void)
{
    if (s_view_created) {
        pomodoro_view_destroy(&s_view);
        s_view_created = false;
    }
    if (s_face != NULL && lv_obj_is_valid(s_face)) {
        lv_obj_delete(s_face);
    }
    s_face = NULL;
}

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
    if (!open) {
        return;
    }
    post(APP_UI_CMD_HOLD_CANCEL);
    if (s_state.running != 0U) {
        post(APP_UI_CMD_POMODORO_PAUSE);
    }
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

void pomodoro_controller_build(lv_obj_t *screen)
{
    destroy_owned_face();
    s_state = (app_ui_pomodoro_state_t){0};
    s_exit_handled = false;
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    s_face = lv_obj_create(screen);
    if (s_face == NULL) {
        return;
    }
    const int32_t safe_size = ui_metrics_round_safe_size();
    lv_obj_set_size(s_face, safe_size, safe_size);
    lv_obj_center(s_face);
    lv_obj_remove_flag(s_face, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_face, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(s_face, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_face, lv_color_hex(0x17112E), 0);
    lv_obj_set_style_bg_opa(s_face, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_face, 0, 0);
    lv_obj_set_style_pad_all(s_face, 0, 0);
    s_view_created =
        pomodoro_view_create(&s_view, s_face, &s_callbacks);
    if (!s_view_created) {
        destroy_owned_face();
    }
}

void pomodoro_controller_destroy(void)
{
    destroy_owned_face();
    s_state = (app_ui_pomodoro_state_t){0};
    s_exit_handled = false;
}

void pomodoro_controller_enter(void)
{
    s_exit_handled = false;
    post(APP_UI_CMD_REQUEST_STATE);
}
void pomodoro_controller_leave(void)
{
    post(APP_UI_CMD_HOLD_CANCEL);
}

void pomodoro_controller_state(const app_ui_msg_t *message)
{
    if (message == NULL || message->type != APP_UI_STATE_POMODORO) return;
    const app_ui_pomodoro_state_t next = message->payload.pomodoro;
    if (next.exit_requested != 0U) {
        if (!s_exit_handled) {
            const esp_err_t result = lv_lib_pm_pop_ex(
                LV_LIB_PM_TRANSITION_RIGHT);
            s_exit_handled = result == ESP_OK;
            if (result == ESP_ERR_NOT_FOUND) {
                s_exit_handled = lv_lib_pm_goto_root_ex(
                    "wallpaper", LV_LIB_PM_TRANSITION_RIGHT) == ESP_OK;
            }
        }
        return;
    }
    s_exit_handled = false;
    s_state = next;
    if (s_view_created) {
        pomodoro_view_update(&s_view, &s_state);
    }
}

bool pomodoro_controller_render_icon(lv_obj_t *parent)
{
    return pomodoro_view_render_icon(parent);
}
