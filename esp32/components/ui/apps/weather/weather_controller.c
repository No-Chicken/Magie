#include "weather_controller.h"

#include <stddef.h>

#include "lv_lib_pm.h"
#include "weather_view.h"

static lv_obj_t *s_face;
static app_ui_weather_state_t s_state;

static void post(app_ui_command_type_t type)
{
    app_ui_command_t command =
        APP_UI_COMMAND_INITIALIZER(APP_ID_WEATHER, type);
    (void)app_ui_command_post(&command);
}

static void gesture(ui_gesture_t direction, void *context)
{
    (void)context;
    if (direction == UI_GESTURE_LEFT) {
        post(APP_UI_CMD_WEATHER_NEXT);
    } else if (direction == UI_GESTURE_RIGHT) {
        post(APP_UI_CMD_WEATHER_PREVIOUS);
    }
}

static void close(void *context)
{
    (void)context;
    (void)pm_goto("launcher");
}

static const weather_view_callbacks_t s_callbacks = {
    .gesture = gesture,
    .close = close,
};

static void render(void)
{
    if (s_face == NULL) {
        return;
    }
    weather_view_stop();
    lv_obj_clean(s_face);
    (void)weather_view_render(s_face, &s_state, &s_callbacks);
}

void weather_controller_build(lv_obj_t *screen)
{
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    s_face = lv_obj_create(screen);
    lv_obj_set_size(s_face, 464, 464);
    lv_obj_center(s_face);
    lv_obj_remove_flag(s_face, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_face, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(s_face, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_clip_corner(s_face, true, 0);
    lv_obj_set_style_border_width(s_face, 0, 0);
    lv_obj_set_style_pad_all(s_face, 0, 0);
}

void weather_controller_destroy(void)
{
    weather_view_stop();
    s_face = NULL;
}

void weather_controller_enter(void)
{
    post(APP_UI_CMD_OPEN_APP);
    post(APP_UI_CMD_REQUEST_STATE);
}

void weather_controller_leave(void)
{
    weather_view_stop();
    post(APP_UI_CMD_CLOSE_APP);
}

void weather_controller_state(const app_ui_msg_t *message)
{
    if (message == NULL || message->type != APP_UI_STATE_WEATHER) {
        return;
    }
    s_state = message->payload.weather;
    render();
}

bool weather_controller_render_icon(lv_obj_t *parent)
{
    return weather_view_render_icon(parent);
}
