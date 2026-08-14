#include "ui_page_launcher.h"

#include <stddef.h>

#include "app_registry.h"
#include "gesture_router.h"
#include "lv_lib_animation.h"
#include "ui_metrics.h"
#include "ui_fonts.h"

static lv_obj_t *s_surface;
static lv_obj_t *s_content;
static size_t s_selected;
static gesture_router_t s_gesture_router;
static lv_point_t s_press_origin;
static bool s_consume_trailing_click;

static void open_selected(lv_event_t *event)
{
    (void)event;
    if (s_consume_trailing_click) {
        s_consume_trailing_click = false;
        return;
    }
    if (lv_lib_pm_transition_active()) {
        return;
    }
    const ui_app_descriptor_t *app = app_registry_at(s_selected);
    if (app != NULL) {
        (void)lv_lib_pm_push_ex(
            app->page->name, LV_LIB_PM_TRANSITION_LEFT);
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
    lv_obj_add_flag(button, LV_OBJ_FLAG_EVENT_BUBBLE);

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

static gesture_router_input_t launcher_input(lv_indev_t *indev)
{
    gesture_router_input_t input = {
        .origin = s_press_origin,
        .point = s_press_origin,
        .display_width = ui_metrics_width(),
        .display_height = ui_metrics_height(),
        .page_local = true,
        .transition_active = lv_lib_pm_transition_active(),
    };
    if (indev != NULL) {
        lv_indev_get_point(indev, &input.point);
    }
    return input;
}

static void input_event_cb(lv_event_t *event)
{
    lv_indev_t *indev = lv_indev_active();
    if (indev == NULL) {
        return;
    }
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) {
        lv_indev_get_point(indev, &s_press_origin);
        s_consume_trailing_click = false;
        gesture_router_input_t input = launcher_input(indev);
        (void)gesture_router_press(&s_gesture_router, &input);
        return;
    }
    if (code == LV_EVENT_PRESSING) {
        gesture_router_input_t input = launcher_input(indev);
        (void)gesture_router_update(&s_gesture_router, &input);
        return;
    }
    if (code == LV_EVENT_RELEASED) {
        const lv_point_t point = launcher_input(indev).point;
        const gesture_owner_t owner =
            gesture_router_release(&s_gesture_router);
        if (owner != GESTURE_OWNER_NONE) {
            /* Axis lock itself consumes the press sequence. Even a direction
             * with no launcher action must not fall through to CLICKED. */
            s_consume_trailing_click = true;
            lv_indev_wait_release(indev);
        }
        if (owner == GESTURE_OWNER_PAGE &&
            point.y - s_press_origin.y > 0) {
            const esp_err_t result =
                lv_lib_pm_pop_ex(LV_LIB_PM_TRANSITION_DOWN);
            if (result == ESP_ERR_NOT_FOUND) {
                (void)lv_lib_pm_goto_root_ex(
                    "wallpaper", LV_LIB_PM_TRANSITION_DOWN);
            }
        } else if (owner == GESTURE_OWNER_WALLPAPER) {
            const size_t count = app_registry_count();
            if (count >= 2U) {
                const int32_t dx = point.x - s_press_origin.x;
                s_selected = dx < 0
                    ? (s_selected + 1U) % count
                    : (s_selected + count - 1U) % count;
                (void)render_selected();
            }
        }
        return;
    }
    if (code == LV_EVENT_PRESS_LOST) {
        gesture_router_press_lost(&s_gesture_router);
    } else if (code == LV_EVENT_INDEV_RESET) {
        gesture_router_indev_reset(&s_gesture_router);
    } else if (code == LV_EVENT_CANCEL) {
        gesture_router_cancel(&s_gesture_router);
    }
}

static void build(lv_obj_t *screen)
{
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    s_surface = lv_obj_create(screen);
    const int32_t safe_size = ui_metrics_round_safe_size();
    lv_obj_set_size(s_surface, safe_size, safe_size);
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
    gesture_router_init(&s_gesture_router);
    s_consume_trailing_click = false;
    lv_obj_add_event_cb(
        s_surface, input_event_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(
        s_surface, input_event_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(
        s_surface, input_event_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(
        s_surface, input_event_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(
        s_surface, input_event_cb, LV_EVENT_INDEV_RESET, NULL);
    lv_obj_add_event_cb(
        s_surface, input_event_cb, LV_EVENT_CANCEL, NULL);

    s_content = lv_obj_create(s_surface);
    lv_obj_set_size(s_content, safe_size, safe_size);
    lv_obj_center(s_content);
    lv_obj_remove_flag(s_content, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_content, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_style_bg_opa(s_content, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_content, 0, 0);
    lv_obj_set_style_pad_all(s_content, 0, 0);
    (void)render_selected();
}

static void destroy(void)
{
    s_surface = NULL;
    s_content = NULL;
    gesture_router_cancel(&s_gesture_router);
    s_consume_trailing_click = false;
}

const lv_lib_pm_page_t ui_page_launcher = {
    .name = "launcher",
    .build = build,
    .destroy = destroy,
};
