#include "ui_page_home.h"

#include "lv_lib_sheet.h"
#include "gesture_router.h"
#include "lv_lib_pm.h"
#include "ui_metrics.h"
#include "ui_helpers.h"
#include "ui_notify.h"
#include "ui_page_home_panel.h"
#include "ui_page_home_wallpaper.h"
#include "ui_wallpaper_rebind_modal.h"

static lv_obj_t *s_sheet;
static lv_obj_t *s_panel;
static gesture_router_t s_gesture_router;
static lv_point_t s_press_origin;
static bool s_navigation_fired;
static bool s_sheet_control_capture;
static bool s_wallpaper_available;

static void sheet_state_cb(
    lv_obj_t *sheet, lv_lib_sheet_state_t state)
{
    (void)sheet;
    ui_page_home_wallpaper_set_obscured(
        state != LV_LIB_SHEET_SETTLED_CLOSED);
}

static gesture_router_input_t gesture_input(
    lv_indev_t *indev, lv_obj_t *event_target)
{
    gesture_router_input_t input = {
        .origin = s_press_origin,
        .point = s_press_origin,
        .display_width = ui_metrics_width(),
        .display_height = ui_metrics_height(),
        .top_edge_px = ui_metrics_top_edge(),
        .bottom_edge_px = ui_metrics_bottom_edge(),
        .modal_capture = ui_wallpaper_rebind_modal_visible(),
        .sheet_control_hit = lv_lib_sheet_control_hit(
            s_sheet, event_target),
        .sheet_open = lv_lib_sheet_is_open(s_sheet),
        .drawer_open = lv_lib_sheet_is_open(s_sheet) ||
                       lv_lib_sheet_is_dragging(s_sheet),
        .transition_active = lv_lib_pm_transition_active(),
        .preview_lock = s_wallpaper_available &&
                        ui_page_home_wallpaper_input_locked(),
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
        gesture_router_input_t input = gesture_input(
            indev, lv_event_get_target(event));
        input.origin = s_press_origin;
        const gesture_owner_t owner =
            gesture_router_press(&s_gesture_router, &input);
        s_sheet_control_capture = input.sheet_control_hit;
        if (owner == GESTURE_OWNER_SETTINGS_SHEET &&
            !s_sheet_control_capture) {
            lv_lib_sheet_drag_begin(s_sheet, s_press_origin.y);
        }
        s_navigation_fired = false;
        return;
    }
    if (code == LV_EVENT_PRESSING) {
        gesture_router_input_t input = gesture_input(
            indev, lv_event_get_target(event));
        const gesture_owner_t before =
            gesture_router_owner(&s_gesture_router);
        const gesture_owner_t owner =
            gesture_router_update(&s_gesture_router, &input);
        if (owner == GESTURE_OWNER_SETTINGS_SHEET &&
            !s_sheet_control_capture) {
            if (before != GESTURE_OWNER_SETTINGS_SHEET) {
                lv_lib_sheet_drag_begin(
                    s_sheet, s_press_origin.y);
            }
            lv_lib_sheet_drag_update(s_sheet, input.point.y);
        }
        return;
    }
    if (code == LV_EVENT_RELEASED) {
        const gesture_owner_t owner =
            gesture_router_release(&s_gesture_router);
        if (owner == GESTURE_OWNER_SETTINGS_SHEET &&
            !s_sheet_control_capture) {
            lv_lib_sheet_drag_end(s_sheet, false);
        }
        s_sheet_control_capture = false;
        if (s_navigation_fired) {
            return;
        }
        if (owner == GESTURE_OWNER_LAUNCHER) {
            s_navigation_fired =
                lv_lib_pm_push_ex(
                    "launcher", LV_LIB_PM_TRANSITION_UP) == ESP_OK;
        } else if (owner == GESTURE_OWNER_WALLPAPER) {
            const int32_t dx = gesture_input(
                indev, lv_event_get_target(event)).point.x -
                               s_press_origin.x;
            (void)ui_page_home_wallpaper_move(dx < 0 ? 1 : -1);
        }
        return;
    }
    if (code == LV_EVENT_PRESS_LOST) {
        lv_lib_sheet_drag_end(s_sheet, true);
        gesture_router_press_lost(&s_gesture_router);
    } else if (code == LV_EVENT_INDEV_RESET) {
        lv_lib_sheet_drag_end(s_sheet, true);
        gesture_router_indev_reset(&s_gesture_router);
    } else if (code == LV_EVENT_CANCEL) {
        lv_lib_sheet_drag_end(s_sheet, true);
        gesture_router_cancel(&s_gesture_router);
    }
    s_sheet_control_capture = false;
}

static void build(lv_obj_t *screen)
{
    ui_style_screen(screen);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    s_wallpaper_available = ui_page_home_wallpaper_build(screen);
    if (!s_wallpaper_available) {
        lv_obj_t *fallback = lv_label_create(screen);
        if (fallback != NULL) {
            lv_label_set_text(fallback, "Wallpaper unavailable");
            lv_obj_set_style_text_color(fallback, lv_color_white(), 0);
            lv_obj_center(fallback);
        }
    }
    gesture_router_init(&s_gesture_router);
    lv_obj_add_event_cb(screen, input_event_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(screen, input_event_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(screen, input_event_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(screen, input_event_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(screen, input_event_cb, LV_EVENT_INDEV_RESET, NULL);
    lv_obj_add_event_cb(screen, input_event_cb, LV_EVENT_CANCEL, NULL);

    s_sheet = lv_lib_sheet_create(screen, ui_metrics_height());
    if (s_sheet != NULL) {
        lv_lib_sheet_set_state_cb(s_sheet, sheet_state_cb);
        s_panel = ui_page_home_panel_create(
            lv_lib_sheet_get_content(s_sheet));
    }
}

static void destroy(void)
{
    ui_page_home_wallpaper_destroy();
    s_sheet = NULL;
    s_panel = NULL;
    gesture_router_cancel(&s_gesture_router);
    s_navigation_fired = false;
    s_sheet_control_capture = false;
    s_wallpaper_available = false;
    ui_page_home_panel_reset();
}

static void on_notify(int id, const void *data)
{
    (void)data;
    if (id == UI_NOTIFY_LANG_CHANGED) {
        ui_retranslate(lv_screen_active());
    }
}

void ui_page_home_state(const app_ui_msg_t *message)
{
    ui_page_home_wallpaper_state(message);
}

const lv_lib_pm_page_t ui_page_home = {
    .name = "home",
    .build = build,
    .destroy = destroy,
    .on_notify = on_notify,
};
