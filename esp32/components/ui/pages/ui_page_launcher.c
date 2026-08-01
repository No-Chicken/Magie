#include "ui_page_launcher.h"

#include <stddef.h>

#include "app_registry.h"
#include "gesture_router.h"
#include "lv_lib_animation.h"
#include "ui_fonts.h"

static lv_obj_t *s_surface;
static lv_obj_t *s_content;
static size_t s_selected;

static void open_selected(lv_event_t *event)
{
    (void)event;
    const ui_app_descriptor_t *app = app_registry_at(s_selected);
    if (app != NULL) {
        (void)lv_lib_pm_goto(app->page->name);
    }
}

static bool render_selected(void)
{
    if (s_content == NULL) {
        return false;
    }
    lv_obj_clean(s_content);
    const size_t count = app_registry_count();
    if (count == 0U) {
        lv_obj_t *empty = lv_label_create(s_content);
        lv_label_set_text(empty, "No apps");
        lv_obj_set_style_text_font(empty, UI_FONT_22, 0);
        lv_obj_set_style_text_color(empty, lv_color_white(), 0);
        lv_obj_center(empty);
        return true;
    }
    if (s_selected >= count) {
        s_selected = 0U;
    }
    const ui_app_descriptor_t *app = app_registry_at(s_selected);
    if (app == NULL) {
        return false;
    }
    lv_obj_t *button = lv_button_create(s_content);
    lv_obj_set_size(button, 210, 210);
    lv_obj_align(button, LV_ALIGN_CENTER, 0, -18);
    lv_obj_set_style_radius(button, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(0x123566), 0);
    lv_obj_set_style_bg_grad_color(button, lv_color_hex(0x6D3CCF), 0);
    lv_obj_set_style_bg_grad_dir(button, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_border_width(button, 0, 0);
    lv_obj_set_style_shadow_color(button, lv_color_hex(0x8A62FF), 0);
    lv_obj_set_style_shadow_opa(button, LV_OPA_30, 0);
    lv_obj_set_style_shadow_width(button, 18, 0);
    lv_obj_add_event_cb(button, open_selected, LV_EVENT_CLICKED, NULL);

    lv_obj_t *icon = lv_obj_create(button);
    lv_obj_set_size(icon, 156, 156);
    lv_obj_center(icon);
    lv_obj_remove_flag(icon, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(icon, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(icon, 0, 0);
    lv_obj_set_style_pad_all(icon, 0, 0);
    if (!app->render_launcher_icon(icon)) {
        return false;
    }

    lv_obj_t *title = lv_label_create(s_content);
    lv_label_set_text(title, app->display_name);
    lv_obj_set_style_text_font(title, UI_FONT_22, 0);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, 126);

    for (size_t index = 0U; index < count; ++index) {
        const bool active = index == s_selected;
        lv_obj_t *dot = lv_obj_create(s_content);
        lv_obj_set_size(dot, active ? 12 : 8, active ? 12 : 8);
        lv_obj_align(dot, LV_ALIGN_CENTER,
                     (int32_t)(index * 20U) -
                         (int32_t)((count - 1U) * 10U),
                     172);
        lv_obj_remove_flag(dot, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(dot, active ? LV_OPA_COVER : LV_OPA_30, 0);
        lv_obj_set_style_border_width(dot, 0, 0);
    }
    lv_lib_anim_fade_in(s_content, 160U);
    return true;
}

static void gesture(ui_gesture_t direction, void *context)
{
    (void)context;
    const size_t count = app_registry_count();
    if (count < 2U) {
        return;
    }
    lv_indev_t *indev = lv_indev_active();
    if (indev == NULL) {
        return;
    }
    if (direction == UI_GESTURE_LEFT) {
        s_selected = (s_selected + 1U) % count;
    } else if (direction == UI_GESTURE_RIGHT) {
        s_selected = (s_selected + count - 1U) % count;
    } else {
        return;
    }
    lv_indev_wait_release(indev);
    (void)render_selected();
}

static void build(lv_obj_t *screen)
{
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    s_surface = lv_obj_create(screen);
    lv_obj_set_size(s_surface, 464, 464);
    lv_obj_center(s_surface);
    lv_obj_remove_flag(
        s_surface, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(s_surface, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(s_surface, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_clip_corner(s_surface, true, 0);
    lv_obj_set_style_bg_color(s_surface, lv_color_hex(0x080D18), 0);
    lv_obj_set_style_bg_opa(s_surface, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_surface, 0, 0);
    lv_obj_set_style_pad_all(s_surface, 0, 0);
    (void)gesture_router_attach(s_surface, gesture, NULL);

    s_content = lv_obj_create(s_surface);
    lv_obj_set_size(s_content, 464, 464);
    lv_obj_center(s_content);
    lv_obj_remove_flag(s_content, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(s_content, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_content, 0, 0);
    lv_obj_set_style_pad_all(s_content, 0, 0);
    (void)render_selected();
}

static void destroy(void)
{
    s_surface = NULL;
    s_content = NULL;
}

const lv_lib_pm_page_t ui_page_launcher = {
    .name = "launcher",
    .build = build,
    .destroy = destroy,
};
