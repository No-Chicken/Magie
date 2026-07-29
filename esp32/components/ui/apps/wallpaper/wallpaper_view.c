#include "wallpaper_view.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui_fonts.h"

static lv_obj_t *s_hold_arc;
static lv_obj_t *s_input_target;
static lv_obj_t *s_current_image;
static lv_obj_t *s_neighbor_image;
static lv_obj_t *s_delete_panel;
static const wallpaper_view_callbacks_t *s_input_callbacks;
static wallpaper_view_drag_t s_drag;
static bool s_pressed;
static bool s_hold_cancelled;
static bool s_delete_reveal_dispatched;

void wallpaper_view_drag_begin(
    wallpaper_view_drag_t *drag, int32_t x, int32_t y)
{
    if (drag == NULL) {
        return;
    }
    memset(drag, 0, sizeof(*drag));
    drag->start_x = x;
    drag->start_y = y;
}

wallpaper_view_drag_axis_t wallpaper_view_drag_update(
    wallpaper_view_drag_t *drag, int32_t x, int32_t y)
{
    if (drag == NULL) {
        return WALLPAPER_VIEW_DRAG_UNDECIDED;
    }
    const int32_t dx = x - drag->start_x;
    const int32_t dy = y - drag->start_y;
    if (drag->axis == WALLPAPER_VIEW_DRAG_UNDECIDED) {
        if (abs(dx) < WALLPAPER_VIEW_DIRECTION_LOCK_PX &&
            abs(dy) < WALLPAPER_VIEW_DIRECTION_LOCK_PX) {
            return WALLPAPER_VIEW_DRAG_UNDECIDED;
        }
        drag->axis =
            abs(dx) >= abs(dy)
                ? WALLPAPER_VIEW_DRAG_HORIZONTAL
                : WALLPAPER_VIEW_DRAG_VERTICAL;
    }
    if (drag->axis == WALLPAPER_VIEW_DRAG_HORIZONTAL) {
        drag->offset = dx;
        drag->navigation_direction = dx < 0 ? 1 : -1;
    } else {
        drag->offset = dy > 0 ? dy : 0;
        drag->navigation_direction = 0;
    }
    return (wallpaper_view_drag_axis_t)drag->axis;
}

wallpaper_view_settle_t wallpaper_view_drag_settle(
    const wallpaper_view_drag_t *drag, bool complete,
    int32_t width)
{
    wallpaper_view_settle_t settle = {
        .duration_ms = WALLPAPER_VIEW_SETTLE_MS,
        .completed = complete,
    };
    if (drag == NULL || width <= 0) {
        return settle;
    }
    settle.start_offset = drag->offset;
    if (complete &&
        drag->axis == WALLPAPER_VIEW_DRAG_HORIZONTAL) {
        settle.target_offset =
            drag->navigation_direction > 0 ? -width : width;
    }
    return settle;
}

static lv_obj_t *text(
    lv_obj_t *parent, const char *copy, const lv_font_t *font,
    int32_t width, int32_t y, uint32_t color)
{
    lv_obj_t *label = lv_label_create(parent);
    if (label == NULL) {
        return NULL;
    }
    lv_label_set_text(label, copy);
    lv_obj_set_width(label, width);
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_align(label, LV_ALIGN_TOP_MID, 0, y);
    return label;
}

static void style_photo_tile(
    lv_obj_t *tile, lv_color_t color, lv_opa_t opacity)
{
    lv_obj_remove_flag(
        tile, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(tile, 14, 0);
    lv_obj_set_style_bg_color(tile, color, 0);
    lv_obj_set_style_bg_opa(tile, opacity, 0);
    lv_obj_set_style_border_color(tile, lv_color_white(), 0);
    lv_obj_set_style_border_width(tile, 4, 0);
    lv_obj_set_style_border_opa(tile, opacity, 0);
    lv_obj_set_style_pad_all(tile, 0, 0);
}

static void cancel_hold(
    const wallpaper_view_callbacks_t *callbacks)
{
    if (!s_hold_cancelled && callbacks != NULL &&
        callbacks->hold_cancel != NULL) {
        callbacks->hold_cancel(callbacks->context);
        s_hold_cancelled = true;
    }
}

static void position_images(int32_t offset, int8_t direction)
{
    if (s_current_image != NULL &&
        lv_obj_is_valid(s_current_image)) {
        lv_obj_set_pos(s_current_image, offset, 0);
    }
    if (s_neighbor_image != NULL &&
        lv_obj_is_valid(s_neighbor_image)) {
        const int32_t origin =
            direction > 0 ? 464 : -464;
        lv_obj_set_pos(s_neighbor_image, origin + offset, 0);
    }
}

#ifdef ESP_PLATFORM
typedef struct {
    lv_obj_t *object;
    uint32_t neighbor_item_id;
    const wallpaper_view_callbacks_t *callbacks;
} wallpaper_settle_context_t;

static wallpaper_settle_context_t s_settle;

static void set_image_x(void *object, int32_t value)
{
    lv_obj_set_x((lv_obj_t *)object, value);
}

static void settle_ready(lv_anim_t *animation)
{
    (void)animation;
    if (s_settle.callbacks != NULL &&
        s_settle.callbacks->transition_complete != NULL &&
        s_settle.neighbor_item_id != 0U) {
        s_settle.callbacks->transition_complete(
            s_settle.neighbor_item_id,
            s_settle.callbacks->context);
    }
}

static void animate_transition(
    int8_t direction, uint32_t neighbor_item_id,
    const wallpaper_view_callbacks_t *callbacks)
{
    if (s_current_image == NULL ||
        !lv_obj_is_valid(s_current_image)) {
        return;
    }
    const int32_t current_target =
        direction > 0 ? -464 : 464;
    s_settle = (wallpaper_settle_context_t){
        .object = s_current_image,
        .neighbor_item_id = neighbor_item_id,
        .callbacks = callbacks,
    };
    lv_anim_t animation;
    lv_anim_init(&animation);
    lv_anim_set_var(&animation, s_current_image);
    lv_anim_set_exec_cb(&animation, set_image_x);
    lv_anim_set_values(&animation, 0, current_target);
    lv_anim_set_duration(&animation, WALLPAPER_VIEW_SETTLE_MS);
    lv_anim_set_path_cb(&animation, lv_anim_path_ease_out);
    lv_anim_set_ready_cb(&animation, settle_ready);
    (void)lv_anim_start(&animation);
    if (s_neighbor_image != NULL &&
        lv_obj_is_valid(s_neighbor_image)) {
        lv_anim_init(&animation);
        lv_anim_set_var(&animation, s_neighbor_image);
        lv_anim_set_exec_cb(&animation, set_image_x);
        lv_anim_set_values(
            &animation, direction > 0 ? 464 : -464, 0);
        lv_anim_set_duration(
            &animation, WALLPAPER_VIEW_SETTLE_MS);
        lv_anim_set_path_cb(
            &animation, lv_anim_path_ease_out);
        (void)lv_anim_start(&animation);
    }
}
#else
static void animate_transition(
    int8_t direction, uint32_t neighbor_item_id,
    const wallpaper_view_callbacks_t *callbacks)
{
    position_images(
        direction > 0 ? -464 : 464, direction);
    if (callbacks != NULL &&
        callbacks->transition_complete != NULL &&
        neighbor_item_id != 0U) {
        callbacks->transition_complete(
            neighbor_item_id, callbacks->context);
    }
}
#endif

static void dispatch_gesture(
    const wallpaper_view_callbacks_t *callbacks)
{
    lv_indev_t *indev = lv_indev_active();
    if (callbacks == NULL || callbacks->swipe == NULL ||
        indev == NULL) {
        return;
    }
    const ui_gesture_t direction =
        gesture_router_decode(lv_indev_get_gesture_dir(indev));
    if (direction == UI_GESTURE_LEFT) {
        callbacks->swipe(1, callbacks->context);
    } else if (direction == UI_GESTURE_RIGHT) {
        callbacks->swipe(-1, callbacks->context);
    } else if (direction == UI_GESTURE_DOWN &&
               callbacks->delete_reveal != NULL) {
        callbacks->delete_reveal(callbacks->context);
    }
}

static void input_event_cb(lv_event_t *event)
{
    const wallpaper_view_callbacks_t *callbacks =
        lv_event_get_user_data(event);
    if (callbacks == NULL) {
        return;
    }
    switch (lv_event_get_code(event)) {
        case LV_EVENT_PRESSED:
            s_pressed = true;
            s_hold_cancelled = false;
            s_delete_reveal_dispatched = false;
#ifdef ESP_PLATFORM
            {
                lv_point_t point = {0};
                lv_indev_t *indev = lv_indev_active();
                if (indev != NULL) {
                    lv_indev_get_point(indev, &point);
                }
                wallpaper_view_drag_begin(
                    &s_drag, point.x, point.y);
            }
#else
            wallpaper_view_drag_begin(&s_drag, 0, 0);
#endif
            callbacks->hold_begin(callbacks->context);
            break;
        case LV_EVENT_PRESSING:
#ifdef ESP_PLATFORM
            if (s_pressed) {
                lv_point_t point = {0};
                lv_indev_t *indev = lv_indev_active();
                if (indev == NULL) {
                    break;
                }
                lv_indev_get_point(indev, &point);
                const wallpaper_view_drag_axis_t axis =
                    wallpaper_view_drag_update(
                        &s_drag, point.x, point.y);
                if (axis == WALLPAPER_VIEW_DRAG_HORIZONTAL) {
                    cancel_hold(callbacks);
                    position_images(
                        s_drag.offset,
                        s_drag.navigation_direction);
                } else if (
                    axis == WALLPAPER_VIEW_DRAG_VERTICAL) {
                    cancel_hold(callbacks);
                    if (!s_delete_reveal_dispatched &&
                        s_drag.offset >=
                            WALLPAPER_VIEW_DIRECTION_LOCK_PX &&
                        callbacks->delete_reveal != NULL) {
                        callbacks->delete_reveal(
                            callbacks->context);
                        s_delete_reveal_dispatched = true;
                    }
                }
            }
#endif
            break;
        case LV_EVENT_RELEASED:
            if (s_pressed) {
                s_pressed = false;
                if (s_drag.axis ==
                    WALLPAPER_VIEW_DRAG_HORIZONTAL) {
                    if (callbacks->swipe != NULL) {
                        callbacks->swipe(
                            s_drag.navigation_direction,
                            callbacks->context);
                    }
                } else if (!s_hold_cancelled) {
                    callbacks->hold_release(
                        callbacks->context);
                }
            }
            break;
        case LV_EVENT_GESTURE:
            if (s_pressed) {
                s_pressed = false;
                cancel_hold(callbacks);
            }
            dispatch_gesture(callbacks);
            break;
        case LV_EVENT_PRESS_LOST:
        case LV_EVENT_INDEV_RESET:
        case LV_EVENT_CANCEL:
            if (s_pressed) {
                s_pressed = false;
                cancel_hold(callbacks);
            }
            position_images(0, 0);
            break;
        default:
            break;
    }
}

static void delete_cb(lv_event_t *event)
{
    const wallpaper_view_callbacks_t *callbacks =
        lv_event_get_user_data(event);
    if (callbacks != NULL && callbacks->delete_tap != NULL) {
        callbacks->delete_tap(callbacks->context);
    }
}

static void register_input_events(
    lv_obj_t *target,
    const wallpaper_view_callbacks_t *callbacks)
{
    static const lv_event_code_t events[] = {
        LV_EVENT_PRESSED,
        LV_EVENT_PRESSING,
        LV_EVENT_RELEASED,
        LV_EVENT_GESTURE,
        LV_EVENT_PRESS_LOST,
        LV_EVENT_INDEV_RESET,
        LV_EVENT_CANCEL,
    };
    for (size_t index = 0U;
         index < sizeof(events) / sizeof(events[0]); ++index) {
        lv_obj_add_event_cb(
            target, input_event_cb, events[index],
            (void *)callbacks);
    }
    s_input_target = target;
    s_input_callbacks = callbacks;
    s_pressed = false;
    s_hold_cancelled = false;
    s_delete_reveal_dispatched = false;
}

static void unregister_input_events(void)
{
    if (s_input_target != NULL && s_input_callbacks != NULL &&
        lv_obj_is_valid(s_input_target)) {
        (void)lv_obj_remove_event_cb_with_user_data(
            s_input_target, input_event_cb,
            (void *)s_input_callbacks);
    }
    s_input_target = NULL;
    s_input_callbacks = NULL;
    s_pressed = false;
    s_hold_cancelled = false;
    s_delete_reveal_dispatched = false;
}

static bool create_hold_arc(lv_obj_t *parent)
{
    s_hold_arc = lv_arc_create(parent);
    if (s_hold_arc == NULL) {
        return false;
    }
    lv_obj_set_size(s_hold_arc, 420, 420);
    lv_obj_center(s_hold_arc);
    lv_obj_remove_flag(s_hold_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_style(
        s_hold_arc, NULL, LV_PART_KNOB | LV_STATE_ANY);
    lv_arc_set_range(s_hold_arc, 0, 100);
    lv_arc_set_rotation(s_hold_arc, 270);
    lv_arc_set_value(s_hold_arc, 0);
    lv_obj_set_style_arc_opa(
        s_hold_arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(
        s_hold_arc, 10, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(
        s_hold_arc, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(
        s_hold_arc, true, LV_PART_INDICATOR);
    lv_obj_add_flag(s_hold_arc, LV_OBJ_FLAG_HIDDEN);
    return true;
}

static lv_obj_t *create_image(
    lv_obj_t *parent, const lv_image_dsc_t *descriptor,
    int32_t x)
{
    if (descriptor == NULL) {
        return NULL;
    }
    lv_obj_t *image = lv_image_create(parent);
    if (image == NULL) {
        return NULL;
    }
    lv_image_set_src(image, descriptor);
    lv_obj_set_size(image, 464, 464);
    lv_image_set_inner_align(image, LV_IMAGE_ALIGN_COVER);
    lv_obj_set_pos(image, x, 0);
    lv_obj_remove_flag(image, LV_OBJ_FLAG_CLICKABLE);
    return image;
}

static bool render_status(
    lv_obj_t *parent, const wallpaper_view_render_data_t *data)
{
    if (text(
            parent, data->status, UI_FONT_16,
            220, 28, 0xFFFFFF) == NULL ||
        text(
            parent, data->detail, UI_FONT_12,
            260, 52, 0xB9C5DC) == NULL) {
        return false;
    }
    lv_obj_t *progress = lv_arc_create(parent);
    if (progress == NULL) {
        return false;
    }
    lv_obj_set_size(progress, 32, 32);
    lv_obj_align(progress, LV_ALIGN_TOP_MID, 142, 36);
    lv_obj_remove_style(
        progress, NULL, LV_PART_KNOB | LV_STATE_ANY);
    lv_obj_remove_flag(progress, LV_OBJ_FLAG_CLICKABLE);
    lv_arc_set_range(progress, 0, 100);
    lv_arc_set_value(progress, data->transfer_percent);
    lv_obj_set_style_arc_width(progress, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_width(progress, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(
        progress, lv_color_hex(0x263454), LV_PART_MAIN);
    lv_obj_set_style_arc_color(
        progress, lv_color_hex(0x74A7FF), LV_PART_INDICATOR);
    if (!data->transfer_visible) {
        lv_obj_add_flag(progress, LV_OBJ_FLAG_HIDDEN);
    }
    return true;
}

static bool render_delete_panel(
    lv_obj_t *parent, const wallpaper_view_render_data_t *data,
    const wallpaper_view_callbacks_t *callbacks)
{
    s_delete_panel = lv_obj_create(parent);
    if (s_delete_panel == NULL) {
        return false;
    }
    lv_obj_set_size(s_delete_panel, 248, 66);
    lv_obj_align(s_delete_panel, LV_ALIGN_BOTTOM_MID, 0, -81);
    lv_obj_remove_flag(s_delete_panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_radius(s_delete_panel, 30, 0);
    lv_obj_set_style_bg_color(
        s_delete_panel, lv_color_hex(0x121B2E), 0);
    lv_obj_set_style_bg_opa(s_delete_panel, LV_OPA_80, 0);
    lv_obj_set_style_border_width(s_delete_panel, 0, 0);
    lv_obj_set_style_pad_all(s_delete_panel, 0, 0);

    lv_obj_t *button = lv_button_create(s_delete_panel);
    if (button == NULL) {
        return false;
    }
    lv_obj_set_size(button, 180, 50);
    lv_obj_center(button);
    lv_obj_set_style_radius(button, 25, 0);
    lv_obj_set_style_bg_color(
        button,
        data->delete_state == 2U
            ? lv_color_hex(0xD5485A)
            : lv_color_hex(0x7A3040),
        0);
    lv_obj_add_event_cb(
        button, delete_cb, LV_EVENT_CLICKED,
        (void *)callbacks);
    if (data->delete_blocked ||
        data->delete_state == 0U ||
        data->delete_state == 3U) {
        lv_obj_add_state(button, LV_STATE_DISABLED);
    }
    lv_obj_t *label = text(
        button,
        data->delete_state == 2U
            ? "Confirm delete"
            : data->delete_state == 3U
                ? "Deleting..."
                : "Delete",
        UI_FONT_16, 160, 14, 0xFFFFFF);
    if (label == NULL) {
        return false;
    }
    if (data->delete_state == 0U) {
        lv_obj_add_flag(s_delete_panel, LV_OBJ_FLAG_HIDDEN);
    }
    return true;
}

bool wallpaper_view_render_icon(lv_obj_t *parent)
{
    if (parent == NULL) {
        return false;
    }
    lv_obj_t *back_tile = lv_obj_create(parent);
    if (back_tile == NULL) {
        return false;
    }
    lv_obj_set_size(back_tile, 92, 72);
    lv_obj_align(back_tile, LV_ALIGN_CENTER, -10, -10);
    style_photo_tile(
        back_tile, lv_color_hex(0x8CB9FF), LV_OPA_60);
    lv_obj_t *front_tile = lv_obj_create(parent);
    if (front_tile == NULL) {
        lv_obj_delete(back_tile);
        return false;
    }
    lv_obj_set_size(front_tile, 92, 72);
    lv_obj_align(front_tile, LV_ALIGN_CENTER, 10, 10);
    style_photo_tile(
        front_tile, lv_color_hex(0x355DA8), LV_OPA_COVER);
    return true;
}

bool wallpaper_view_render_carousel(
    lv_obj_t *parent, const wallpaper_view_render_data_t *data,
    const wallpaper_view_callbacks_t *callbacks)
{
    if (parent == NULL || data == NULL || callbacks == NULL) {
        return false;
    }
    lv_obj_t *target = lv_obj_create(parent);
    if (target == NULL) {
        return false;
    }
    lv_obj_set_size(target, 464, 464);
    lv_obj_center(target);
    lv_obj_remove_flag(target, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(target, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(target, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_clip_corner(target, true, 0);
    lv_obj_set_style_border_width(target, 0, 0);
    lv_obj_set_style_pad_all(target, 0, 0);
    s_current_image =
        create_image(target, data->current_image, 0);
    const int32_t neighbor_x =
        data->neighbor_direction > 0 ? 464 : -464;
    s_neighbor_image = create_image(
        target, data->neighbor_image, neighbor_x);
    register_input_events(target, callbacks);

    char footer[WALLPAPER_VIEW_DETAIL_BYTES];
    if (data->empty) {
        footer[0] = '\0';
    } else {
        (void)snprintf(
            footer, sizeof(footer), "%s  %u/%u",
            data->title,
            (unsigned)(data->focused_index + 1U),
            (unsigned)data->total_count);
    }
    lv_obj_t *footer_label = text(
        parent, footer, UI_FONT_16,
        220, 354, 0xFFFFFF);
    if (footer_label == NULL || !render_status(parent, data) ||
        !render_delete_panel(parent, data, callbacks)) {
        return false;
    }
    if (data->delete_state != 0U) {
        lv_obj_add_flag(footer_label, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_t *empty_title = text(
        parent, "No wallpapers", UI_FONT_22,
        220, 190, 0xFFFFFF);
    lv_obj_t *empty_detail = text(
        parent, "Add from EEPaki", UI_FONT_16,
        260, 226, 0xB9C5DC);
    if (empty_title == NULL || empty_detail == NULL) {
        return false;
    }
    if (!data->empty) {
        lv_obj_add_flag(empty_title, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(empty_detail, LV_OBJ_FLAG_HIDDEN);
    }
    if (!create_hold_arc(parent)) {
        return false;
    }
    if (data->transition_active &&
        data->neighbor_image != NULL) {
        animate_transition(
            data->neighbor_direction,
            data->neighbor_item_id, callbacks);
    }
    return true;
}

void wallpaper_view_set_hold_progress(bool active, uint8_t percent)
{
    if (s_hold_arc == NULL || !lv_obj_is_valid(s_hold_arc)) {
        return;
    }
    if (percent > 100U) {
        percent = 100U;
    }
    lv_arc_set_value(s_hold_arc, percent);
    if (active) {
        lv_obj_remove_flag(s_hold_arc, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(s_hold_arc);
    } else {
        lv_obj_add_flag(s_hold_arc, LV_OBJ_FLAG_HIDDEN);
    }
}

void wallpaper_view_stop(void)
{
    unregister_input_events();
#ifdef ESP_PLATFORM
    if (s_current_image != NULL) {
        (void)lv_anim_delete(s_current_image, set_image_x);
    }
    if (s_neighbor_image != NULL) {
        (void)lv_anim_delete(s_neighbor_image, set_image_x);
    }
#endif
    s_hold_arc = NULL;
    s_current_image = NULL;
    s_neighbor_image = NULL;
    s_delete_panel = NULL;
}
