#include "wallpaper_controller.h"

#include <stddef.h>
#include <string.h>

#include "app_events.h"
#include "lv_lib_pm.h"
#include "wallpaper_view.h"

static lv_obj_t *s_face;
static app_ui_wallpaper_state_t s_state;
static bool s_rendered;

static void post_command(app_ui_command_type_t type, uint32_t item_id)
{
    app_ui_command_t command =
        APP_UI_COMMAND_INITIALIZER(APP_ID_WALLPAPER, type);
    command.payload.wallpaper_select.item_id = item_id;
    (void)app_ui_command_post(&command);
}

static void select(uint8_t index, void *context)
{
    (void)context;
    if (index >= s_state.item_count ||
        index >= APP_UI_WALLPAPER_PAGE_ITEMS ||
        s_state.items[index].item_id == 0U ||
        s_state.items[index].available == 0U) {
        return;
    }
    post_command(
        APP_UI_CMD_WALLPAPER_SELECT,
        s_state.items[index].item_id);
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

static bool selected_view_index(uint8_t *index)
{
    if (index == NULL || s_state.selected_item_id == 0U) {
        return false;
    }
    const uint8_t item_count =
        s_state.item_count < APP_UI_WALLPAPER_PAGE_ITEMS
            ? s_state.item_count
            : APP_UI_WALLPAPER_PAGE_ITEMS;
    for (uint8_t item_index = 0U;
         item_index < item_count;
         ++item_index) {
        if (s_state.items[item_index].item_id ==
                s_state.selected_item_id &&
            s_state.items[item_index].available != 0U) {
            *index = item_index;
            return true;
        }
    }
    return false;
}

static void render(void)
{
    if (s_face == NULL) {
        return;
    }
    wallpaper_view_stop();
    lv_obj_clean(s_face);
    uint8_t selected_index = 0U;
    if (s_state.page == 2U &&
        selected_view_index(&selected_index)) {
        (void)wallpaper_view_render_fullscreen(
            s_face, selected_index, &s_callbacks);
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
    post_command(APP_UI_CMD_CLOSE_APP, 0U);
    wallpaper_view_stop();
    s_face = NULL;
    s_rendered = false;
}

void wallpaper_controller_enter(void)
{
    post_command(APP_UI_CMD_OPEN_APP, 0U);
}

void wallpaper_controller_leave(void)
{
    post_command(APP_UI_CMD_HOLD_CANCEL, 0U);
    post_command(APP_UI_CMD_CLOSE_APP, 0U);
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
        next.selected_item_id != s_state.selected_item_id ||
        next.total_count != s_state.total_count ||
        next.page_offset != s_state.page_offset ||
        next.item_count != s_state.item_count ||
        memcmp(next.items, s_state.items, sizeof(next.items)) != 0;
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
