#include "weather_controller.h"
#include "ui_metrics.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include "lv_lib_pm.h"
#include "weather_view.h"

static lv_obj_t *s_face;
static app_ui_weather_state_t s_state;
static bool s_rendered;
static bool s_exit_navigation_requested;

static void post(app_ui_command_type_t type)
{
    app_ui_command_t command =
        APP_UI_COMMAND_INITIALIZER(APP_ID_WEATHER, type);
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

static const weather_view_callbacks_t s_callbacks = {
    .hold_begin = hold_begin,
    .hold_release = hold_release,
    .hold_cancel = hold_cancel,
};

static bool render(void)
{
    if (s_face == NULL) {
        return false;
    }
    weather_view_stop();
    lv_obj_clean(s_face);
    if (!weather_view_render(s_face, &s_state, &s_callbacks)) {
        weather_view_stop();
        lv_obj_clean(s_face);
        s_rendered = false;
        return false;
    }
    weather_view_set_hold_progress(
        s_state.hold_active != 0U, s_state.hold_percent);
    s_rendered = true;
    return true;
}

static bool same_content(const app_ui_weather_state_t *left,
                         const app_ui_weather_state_t *right)
{
    return left->condition == right->condition &&
           left->theme == right->theme &&
           left->status == right->status &&
           left->temperature_c == right->temperature_c &&
           left->humidity_percent == right->humidity_percent &&
           strncmp(left->name, right->name, sizeof(left->name)) == 0 &&
           strncmp(left->description, right->description,
                   sizeof(left->description)) == 0 &&
           strncmp(left->metric, right->metric, sizeof(left->metric)) == 0;
}

void weather_controller_build(lv_obj_t *screen)
{
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    s_face = lv_obj_create(screen);
    const int32_t safe_size = ui_metrics_round_safe_size();
    lv_obj_set_size(s_face, safe_size, safe_size);
    lv_obj_center(s_face);
    lv_obj_remove_flag(s_face, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_face, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(s_face, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_clip_corner(s_face, true, 0);
    lv_obj_set_style_border_width(s_face, 0, 0);
    lv_obj_set_style_pad_all(s_face, 0, 0);
    s_rendered = false;
    s_exit_navigation_requested = false;
}

void weather_controller_destroy(void)
{
    s_face = NULL;
    s_rendered = false;
    s_exit_navigation_requested = false;
}

void weather_controller_enter(void)
{
    s_exit_navigation_requested = false;
    post(APP_UI_CMD_OPEN_APP);
    post(APP_UI_CMD_REQUEST_STATE);
}

void weather_controller_leave(void)
{
    post(APP_UI_CMD_HOLD_CANCEL);
    weather_view_stop();
    post(APP_UI_CMD_CLOSE_APP);
    s_rendered = false;
    s_exit_navigation_requested = false;
}

void weather_controller_state(const app_ui_msg_t *message)
{
    if (message == NULL || message->type != APP_UI_STATE_WEATHER) {
        return;
    }
    const app_ui_weather_state_t next = message->payload.weather;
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
        !s_rendered || !same_content(&next, &s_state);
    s_state = next;
    if (content_changed) {
        (void)render();
    } else {
        weather_view_set_hold_progress(
            s_state.hold_active != 0U, s_state.hold_percent);
    }
}

bool weather_controller_render_icon(lv_obj_t *parent)
{
    return weather_view_render_icon(parent);
}
