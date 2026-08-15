#include "ui_global_settings_sheet.h"

#include <stdlib.h>
#include <string.h>

#include "gesture_router.h"
#include "lv_lib_sheet.h"
#include "ui_metrics.h"
#include "ui_settings_panel.h"

static lv_obj_t *s_sensor;
static lv_obj_t *s_capture;
static lv_obj_t *s_sheet;
static lv_obj_t *s_panel;
static ui_global_settings_sheet_callbacks_t s_callbacks;
static lv_point_t s_press_origin;
static bool s_press_active;
static bool s_axis_cancelled;
static bool s_sheet_dragging;
static bool s_control_capture;
static bool s_obscured;
static bool s_modal_blocked;
static bool s_battery_seen;
static int32_t s_battery_percent;

static bool valid(const lv_obj_t *object)
{
    return object != NULL && lv_obj_is_valid(object);
}

static void set_obscured(bool obscured)
{
    if (s_obscured == obscured) {
        return;
    }
    s_obscured = obscured;
    if (s_callbacks.obscured_changed != NULL) {
        s_callbacks.obscured_changed(obscured, s_callbacks.context);
    }
}

static void sensor_foreground(void)
{
    if (!s_modal_blocked && valid(s_sensor)) {
        lv_obj_remove_flag(s_sensor, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(s_sensor);
    }
}

static void clear_press(void)
{
    s_press_origin = (lv_point_t){0};
    s_press_active = false;
    s_axis_cancelled = false;
    s_sheet_dragging = false;
    s_control_capture = false;
}

static void sheet_state_changed(
    lv_obj_t *sheet, lv_lib_sheet_state_t state)
{
    (void)sheet;
    if (state == LV_LIB_SHEET_SETTLED_CLOSED) {
        clear_press();
        if (valid(s_capture)) {
            lv_obj_add_flag(s_capture, LV_OBJ_FLAG_HIDDEN);
        }
        set_obscured(false);
        sensor_foreground();
        return;
    }
    if (valid(s_capture)) {
        lv_obj_remove_flag(s_capture, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(s_capture);
    }
    set_obscured(true);
}

static void capture_deleted(lv_event_t *event)
{
    if (lv_event_get_target(event) != s_capture) {
        return;
    }
    s_capture = NULL;
    s_sheet = NULL;
    s_panel = NULL;
    clear_press();
    ui_settings_panel_reset();
    set_obscured(false);
}

static void sensor_deleted(lv_event_t *event)
{
    if (lv_event_get_target(event) == s_sensor) {
        s_sensor = NULL;
        clear_press();
    }
}

static void discard_capture(void)
{
    if (valid(s_capture)) {
        lv_obj_delete(s_capture);
    } else {
        s_capture = NULL;
        s_sheet = NULL;
        s_panel = NULL;
        ui_settings_panel_reset();
        clear_press();
        set_obscured(false);
    }
}

static void capture_event_cb(lv_event_t *event);

static bool build_sheet(void)
{
    if (valid(s_capture) && valid(s_sheet) && valid(s_panel)) {
        return true;
    }
    discard_capture();
    lv_obj_t *top = lv_layer_top();
    if (!valid(top)) {
        return false;
    }
    s_capture = lv_obj_create(top);
    if (s_capture == NULL) {
        return false;
    }
    lv_obj_set_size(s_capture, ui_metrics_width(), ui_metrics_height());
    lv_obj_center(s_capture);
    lv_obj_remove_flag(s_capture, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_capture, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(s_capture, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_capture, 0, 0);
    lv_obj_set_style_pad_all(s_capture, 0, 0);
    lv_obj_add_event_cb(s_capture, capture_deleted, LV_EVENT_DELETE, NULL);
    lv_obj_add_event_cb(s_capture, capture_event_cb, LV_EVENT_ALL, NULL);

    s_sheet = lv_lib_sheet_create(s_capture, ui_metrics_height());
    if (s_sheet == NULL) {
        discard_capture();
        return false;
    }
    lv_lib_sheet_set_state_cb(s_sheet, sheet_state_changed);
    s_panel = ui_settings_panel_create(lv_lib_sheet_get_content(s_sheet));
    if (s_panel == NULL) {
        discard_capture();
        return false;
    }
    if (s_battery_seen) {
        ui_settings_panel_set_battery(s_battery_percent);
    }
    lv_obj_add_flag(s_capture, LV_OBJ_FLAG_HIDDEN);
    sensor_foreground();
    return true;
}

static void begin_sheet_drag(int32_t origin_y)
{
    if (!valid(s_sheet) || s_sheet_dragging) {
        return;
    }
    s_sheet_dragging = true;
    lv_lib_sheet_drag_begin(s_sheet, origin_y);
}

static void cancel_gesture(bool force_closed)
{
    if (valid(s_sheet) && s_sheet_dragging) {
        lv_lib_sheet_drag_end(s_sheet, true);
    }
    s_sheet_dragging = false;
    clear_press();
    if (force_closed && valid(s_sheet)) {
        lv_lib_sheet_set_open(s_sheet, false, false);
    } else if (!ui_global_settings_sheet_visible() && valid(s_capture)) {
        lv_obj_add_flag(s_capture, LV_OBJ_FLAG_HIDDEN);
        set_obscured(false);
        sensor_foreground();
    }
}

static void sensor_event_cb(lv_event_t *event)
{
    if (s_modal_blocked || event == NULL) {
        return;
    }
    const lv_event_code_t code = lv_event_get_code(event);
    lv_indev_t *indev = lv_indev_active();
    if (indev == NULL) {
        return;
    }
    if (code == LV_EVENT_PRESSED) {
        if (s_press_active) {
            return;
        }
        (void)build_sheet();
        lv_indev_get_point(indev, &s_press_origin);
        s_press_active = true;
        s_axis_cancelled = false;
        s_sheet_dragging = false;
        s_control_capture = false;
        return;
    }
    if (code == LV_EVENT_PRESSING) {
        if (!s_press_active || s_axis_cancelled) {
            return;
        }
        lv_point_t point = {0};
        lv_indev_get_point(indev, &point);
        const int32_t dx = point.x - s_press_origin.x;
        const int32_t dy = point.y - s_press_origin.y;
        const int32_t abs_x = abs((int)dx);
        const int32_t abs_y = abs((int)dy);
        if (!s_sheet_dragging &&
            abs_x < GESTURE_ROUTER_DIRECTION_LOCK_PX &&
            abs_y < GESTURE_ROUTER_DIRECTION_LOCK_PX) {
            return;
        }
        if (!s_sheet_dragging) {
            const bool horizontal = abs(dx) >= abs(dy);
            if (horizontal) {
                s_axis_cancelled = true;
                return;
            } else if (dy >= GESTURE_ROUTER_DIRECTION_LOCK_PX &&
                       valid(s_sheet)) {
                begin_sheet_drag(s_press_origin.y);
            } else {
                s_axis_cancelled = true;
                return;
            }
        }
        lv_lib_sheet_drag_update(s_sheet, point.y);
        return;
    }
    if (code == LV_EVENT_RELEASED) {
        if (s_press_active && s_sheet_dragging && valid(s_sheet)) {
            /* Once the downward system gesture locks, release commits open;
             * the travel distance only controls the follow position. */
            lv_lib_sheet_drag_end(s_sheet, true);
            lv_lib_sheet_set_open(s_sheet, true, true);
        }
        s_sheet_dragging = false;
        s_press_active = false;
        s_axis_cancelled = false;
        if (!ui_global_settings_sheet_visible()) {
            clear_press();
        }
        return;
    }
    if (code == LV_EVENT_PRESS_LOST ||
        code == LV_EVENT_INDEV_RESET || code == LV_EVENT_CANCEL) {
        cancel_gesture(false);
    }
}

static void capture_event_cb(lv_event_t *event)
{
    if (s_modal_blocked || event == NULL || !valid(s_sheet)) {
        return;
    }
    const lv_event_code_t code = lv_event_get_code(event);
    lv_indev_t *indev = lv_indev_active();
    if (indev == NULL) {
        return;
    }
    if (code == LV_EVENT_PRESSED) {
        if (s_press_active) {
            return;
        }
        lv_indev_get_point(indev, &s_press_origin);
        s_press_active = true;
        s_axis_cancelled = false;
        s_control_capture = lv_lib_sheet_control_hit(
            s_sheet, lv_event_get_target(event));
        s_sheet_dragging = false;
        if (!s_control_capture) {
            begin_sheet_drag(s_press_origin.y);
        }
        return;
    }
    if (code == LV_EVENT_PRESSING) {
        if (!s_press_active || s_control_capture || !s_sheet_dragging) {
            return;
        }
        lv_point_t point = {0};
        lv_indev_get_point(indev, &point);
        lv_lib_sheet_drag_update(s_sheet, point.y);
        return;
    }
    if (code == LV_EVENT_RELEASED) {
        if (s_press_active && !s_control_capture && s_sheet_dragging) {
            lv_point_t point = s_press_origin;
            lv_indev_get_point(indev, &point);
            const bool close =
                point.y - s_press_origin.y <=
                -GESTURE_ROUTER_DIRECTION_LOCK_PX;
            lv_lib_sheet_drag_end(s_sheet, true);
            lv_lib_sheet_set_open(s_sheet, !close, true);
        }
        s_sheet_dragging = false;
        s_press_active = false;
        s_control_capture = false;
        return;
    }
    if (code == LV_EVENT_PRESS_LOST ||
        code == LV_EVENT_INDEV_RESET || code == LV_EVENT_CANCEL) {
        cancel_gesture(false);
    }
}

bool ui_global_settings_sheet_init(
    const ui_global_settings_sheet_callbacks_t *callbacks)
{
    if (callbacks == NULL) {
        return false;
    }
    s_callbacks = *callbacks;
    if (valid(s_sensor)) {
        if (s_modal_blocked) {
            lv_obj_add_flag(s_sensor, LV_OBJ_FLAG_HIDDEN);
        } else {
            sensor_foreground();
        }
        return true;
    }
    lv_obj_t *top = lv_layer_top();
    if (!valid(top)) {
        return false;
    }
    s_sensor = lv_obj_create(top);
    if (s_sensor == NULL) {
        return false;
    }
    lv_obj_set_size(s_sensor, ui_metrics_width(), ui_metrics_top_edge());
    lv_obj_align(s_sensor, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_remove_flag(s_sensor, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_sensor, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(s_sensor, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_sensor, 0, 0);
    lv_obj_set_style_pad_all(s_sensor, 0, 0);
    lv_obj_add_event_cb(s_sensor, sensor_deleted, LV_EVENT_DELETE, NULL);
    lv_obj_add_event_cb(s_sensor, sensor_event_cb, LV_EVENT_ALL, NULL);
    if (s_modal_blocked) {
        lv_obj_add_flag(s_sensor, LV_OBJ_FLAG_HIDDEN);
    } else {
        sensor_foreground();
    }
    return true;
}

bool ui_global_settings_sheet_open(void)
{
    if (s_modal_blocked || !valid(s_sensor) || !build_sheet()) {
        return false;
    }
    clear_press();
    lv_obj_remove_flag(s_capture, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_capture);
    lv_lib_sheet_set_open(s_sheet, true, true);
    return true;
}

void ui_global_settings_sheet_close(void)
{
    if (!valid(s_sheet)) {
        clear_press();
        return;
    }
    if (s_sheet_dragging) {
        lv_lib_sheet_drag_end(s_sheet, true);
        s_sheet_dragging = false;
    }
    clear_press();
    lv_lib_sheet_set_open(s_sheet, false, true);
}

void ui_global_settings_sheet_cancel_input(void)
{
    cancel_gesture(false);
}

void ui_global_settings_sheet_deinit(void)
{
    set_obscured(false);
    clear_press();
    discard_capture();
    if (valid(s_sensor)) {
        lv_obj_delete(s_sensor);
    }
    s_sensor = NULL;
    s_modal_blocked = false;
    s_battery_seen = false;
    s_battery_percent = 0;
    memset(&s_callbacks, 0, sizeof(s_callbacks));
}

bool ui_global_settings_sheet_visible(void)
{
    return valid(s_sheet) &&
           (lv_lib_sheet_is_open(s_sheet) ||
            lv_lib_sheet_is_dragging(s_sheet));
}

bool ui_global_settings_sheet_input_captured(void)
{
    return s_press_active || s_obscured;
}

void ui_global_settings_sheet_set_modal_blocked(bool blocked)
{
    if (s_modal_blocked == blocked) {
        return;
    }
    s_modal_blocked = blocked;
    if (blocked) {
        cancel_gesture(true);
        if (valid(s_sensor)) {
            lv_obj_add_flag(s_sensor, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }
    sensor_foreground();
}

void ui_global_settings_sheet_set_battery(int32_t percent)
{
    s_battery_seen = true;
    s_battery_percent = percent;
    ui_settings_panel_set_battery(percent);
}

lv_obj_t *ui_global_settings_sheet_sensor(void)
{
    return valid(s_sensor) ? s_sensor : NULL;
}

lv_obj_t *ui_global_settings_sheet_capture(void)
{
    return valid(s_capture) ? s_capture : NULL;
}
