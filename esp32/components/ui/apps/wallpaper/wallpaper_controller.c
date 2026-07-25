#include "wallpaper_controller.h"

#include <stddef.h>

#include "app_events.h"
#include "lv_lib_pm.h"
#include "wallpaper_view.h"

static lv_obj_t *s_face;
static app_ui_wallpaper_state_t s_state;
static bool s_rendered;

static void post_command(app_ui_command_type_t type, uint8_t index)
{
    app_ui_command_t command =
        APP_UI_COMMAND_INITIALIZER(APP_ID_WALLPAPER, type);
    command.payload.wallpaper_select.index = index;
    (void)app_ui_command_post(&command);
}

static void select(uint8_t index, void *context)
{
    (void)context;
    post_command(APP_UI_CMD_WALLPAPER_SELECT, index);
}

static void hold_begin(void *context)
{
    (void)context;
    post_command(APP_UI_CMD_HOLD_BEGIN, 0U);
}

static void hold_release(void *context)
{
    (void)context;
    post_command(APP_UI_CMD_HOLD_RELEASE, 0U);
}

static void hold_cancel(void *context)
{
    (void)context;
    post_command(APP_UI_CMD_HOLD_CANCEL, 0U);
}

static const wallpaper_view_callbacks_t s_callbacks = {
    .select = select,
    .hold_begin = hold_begin,
    .hold_release = hold_release,
    .hold_cancel = hold_cancel,
};

static void render(void)
{
    if (s_face == NULL) {
        return;
    }
    wallpaper_view_stop();
    lv_obj_clean(s_face);
    if (s_state.page == 2U && s_state.selected_index != UINT8_MAX) {
        (void)wallpaper_view_render_fullscreen(
            s_face, s_state.selected_index, &s_callbacks);
    } else {
        (void)wallpaper_view_render_gallery(s_face, &s_callbacks);
    }
    wallpaper_view_set_hold_progress(
        s_state.hold_active != 0U, s_state.hold_percent);
    s_rendered = true;
}

void wallpaper_controller_build(lv_obj_t *screen)
{
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    s_face = lv_obj_create(screen);
    lv_obj_set_size(s_face, 464, 464);
    lv_obj_center(s_face);
    lv_obj_remove_flag(s_face, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_face, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(s_face, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_face, lv_color_hex(0x0A1020), 0);
    lv_obj_set_style_bg_opa(s_face, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_face, 0, 0);
    lv_obj_set_style_pad_all(s_face, 0, 0);
    s_rendered = false;
}

void wallpaper_controller_destroy(void)
{
    post_command(APP_UI_CMD_HOLD_CANCEL, 0U);
    wallpaper_view_stop();
    s_face = NULL;
    s_rendered = false;
}

void wallpaper_controller_enter(void)
{
    post_command(APP_UI_CMD_REQUEST_STATE, 0U);
}

void wallpaper_controller_leave(void)
{
    post_command(APP_UI_CMD_HOLD_CANCEL, 0U);
    wallpaper_view_stop();
}

void wallpaper_controller_state(const app_ui_msg_t *message)
{
    if (message == NULL || message->type != APP_UI_STATE_WALLPAPER) {
        return;
    }
    const app_ui_wallpaper_state_t next = message->payload.wallpaper;
    if (next.exit_requested != 0U || next.page == 0U) {
        (void)pm_goto_direct("launcher");
        return;
    }
    const bool content_changed =
        !s_rendered || next.page != s_state.page ||
        next.selected_index != s_state.selected_index ||
        next.count != s_state.count;
    s_state = next;
    if (content_changed) {
        render();
    } else {
        wallpaper_view_set_hold_progress(
            s_state.hold_active != 0U, s_state.hold_percent);
    }
}

bool wallpaper_controller_render_icon(lv_obj_t *parent)
{
    return wallpaper_view_render_icon(parent);
}
