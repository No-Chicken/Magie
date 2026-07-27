#include "wallpaper_view.h"

#include <stddef.h>
#include <stdint.h>

#include "ui_fonts.h"
#include "wallpaper_assets.h"

static lv_obj_t *s_hold_arc;
static lv_obj_t *s_input_target;
static const wallpaper_view_callbacks_t *s_input_callbacks;
static bool s_pressed;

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

static void style_gallery_tile(
    lv_obj_t *tile, lv_color_t color, lv_opa_t opacity)
{
    lv_obj_remove_flag(tile, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_radius(tile, 18, 0);
    lv_obj_set_style_bg_color(tile, color, 0);
    lv_obj_set_style_bg_opa(tile, opacity, 0);
    lv_obj_set_style_border_color(tile, lv_color_white(), 0);
    lv_obj_set_style_border_width(tile, 2, 0);
    lv_obj_set_style_border_opa(tile, opacity, 0);
    lv_obj_set_style_pad_all(tile, 0, 0);
    lv_obj_set_style_clip_corner(tile, true, 0);
}

static void select_cb(lv_event_t *event)
{
    const wallpaper_view_callbacks_t *callbacks =
        lv_event_get_user_data(event);
    const uint32_t item_id = (uint32_t)(uintptr_t)
        lv_obj_get_user_data(lv_event_get_current_target(event));
    if (callbacks != NULL && callbacks->select != NULL &&
        item_id != 0U) {
        callbacks->select(item_id, callbacks->context);
    }
}

static void dispatch_gesture(
    const wallpaper_view_callbacks_t *callbacks)
{
    lv_indev_t *indev = lv_indev_active();
    if (callbacks == NULL || callbacks->gesture == NULL ||
        indev == NULL) {
        return;
    }
    const ui_gesture_t direction =
        gesture_router_decode(lv_indev_get_gesture_dir(indev));
    if (direction != UI_GESTURE_NONE) {
        callbacks->gesture(direction, callbacks->context);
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
            callbacks->hold_begin(callbacks->context);
            break;
        case LV_EVENT_RELEASED:
            if (s_pressed) {
                s_pressed = false;
                callbacks->hold_release(callbacks->context);
            }
            break;
        case LV_EVENT_GESTURE:
            if (s_pressed) {
                s_pressed = false;
                callbacks->hold_cancel(callbacks->context);
            }
            dispatch_gesture(callbacks);
            break;
        case LV_EVENT_PRESS_LOST:
        case LV_EVENT_INDEV_RESET:
        case LV_EVENT_CANCEL:
            if (s_pressed) {
                s_pressed = false;
                callbacks->hold_cancel(callbacks->context);
            }
            break;
        default:
            break;
    }
}

static void add_input_events(
    lv_obj_t *target, const wallpaper_view_callbacks_t *callbacks,
    bool gestures)
{
    lv_obj_add_event_cb(
        target, input_event_cb, LV_EVENT_PRESSED, (void *)callbacks);
    lv_obj_add_event_cb(
        target, input_event_cb, LV_EVENT_RELEASED, (void *)callbacks);
    lv_obj_add_event_cb(
        target, input_event_cb, LV_EVENT_PRESS_LOST, (void *)callbacks);
    lv_obj_add_event_cb(
        target, input_event_cb, LV_EVENT_INDEV_RESET, (void *)callbacks);
    lv_obj_add_event_cb(
        target, input_event_cb, LV_EVENT_CANCEL, (void *)callbacks);
    if (gestures) {
        lv_obj_add_event_cb(
            target, input_event_cb, LV_EVENT_GESTURE,
            (void *)callbacks);
    }
}

static void register_input_events(
    lv_obj_t *target, const wallpaper_view_callbacks_t *callbacks,
    bool gestures)
{
    (void)lv_obj_remove_event_cb_with_user_data(
        target, input_event_cb, (void *)callbacks);
    add_input_events(target, callbacks, gestures);
    s_input_target = target;
    s_input_callbacks = callbacks;
    s_pressed = false;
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

static bool render_status(
    lv_obj_t *parent, const wallpaper_view_render_data_t *data)
{
    if (text(
            parent, data->status, UI_FONT_16,
            220, 52, 0xFFFFFF) == NULL ||
        text(
            parent, data->detail, UI_FONT_12,
            260, 76, 0xB9C5DC) == NULL) {
        return false;
    }
    lv_obj_t *progress = lv_arc_create(parent);
    if (progress == NULL) {
        return false;
    }
    lv_obj_set_size(progress, 32, 32);
    lv_obj_align(progress, LV_ALIGN_TOP_MID, 142, 58);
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

static bool render_card(
    lv_obj_t *parent, const wallpaper_view_item_t *item,
    uint8_t index, const wallpaper_view_callbacks_t *callbacks)
{
    static const int16_t centers[WALLPAPER_VIEW_ITEM_COUNT][2] = {
        {151, 160},
        {315, 160},
        {151, 306},
        {315, 306},
    };
    lv_obj_t *card = lv_obj_create(parent);
    if (card == NULL) {
        return false;
    }
    lv_obj_set_size(card, 112, 112);
    lv_obj_set_pos(
        card, centers[index][0] - 56,
        centers[index][1] - 56);
    style_gallery_tile(
        card,
        item->placeholder ? lv_color_hex(0x17243B)
                          : lv_color_hex(0x29456F),
        item->enabled ? LV_OPA_COVER : LV_OPA_60);
    if (item->enabled) {
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_user_data(
            card, (void *)(uintptr_t)item->item_id);
        lv_obj_add_event_cb(
            card, select_cb, LV_EVENT_CLICKED,
            (void *)callbacks);
        add_input_events(card, callbacks, true);
    } else {
        lv_obj_remove_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_state(card, LV_STATE_DISABLED);
    }

    lv_obj_t *visual = lv_image_create(card);
    if (visual == NULL) {
        return false;
    }
    if (item->image != NULL) {
        lv_image_set_src(visual, item->image);
        lv_obj_set_size(visual, 112, 112);
        lv_image_set_inner_align(visual, LV_IMAGE_ALIGN_COVER);
    } else {
        lv_obj_set_size(visual, 44, 44);
        lv_obj_center(visual);
    }
    lv_obj_remove_flag(visual, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *label = lv_label_create(card);
    if (label == NULL) {
        return false;
    }
    lv_label_set_text(label, item->title);
    lv_obj_set_width(label, 96);
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(label, UI_FONT_12, 0);
    lv_obj_set_style_text_color(label, lv_color_white(), 0);
    lv_obj_align(label, LV_ALIGN_BOTTOM_MID, 0, -8);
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

bool wallpaper_view_render_gallery(
    lv_obj_t *parent, const wallpaper_view_render_data_t *data,
    const wallpaper_view_callbacks_t *callbacks)
{
    if (parent == NULL || data == NULL || callbacks == NULL ||
        data->item_count > WALLPAPER_VIEW_ITEM_COUNT) {
        return false;
    }
    if (text(
            parent, "Wallpaper", UI_FONT_22,
            220, 24, 0xFFFFFF) == NULL ||
        !render_status(parent, data)) {
        return false;
    }
    for (uint8_t index = 0U; index < data->item_count; ++index) {
        if (!render_card(
                parent, &data->items[index],
                index, callbacks)) {
            return false;
        }
    }
    register_input_events(parent, callbacks, true);
    return create_hold_arc(parent);
}

bool wallpaper_view_render_fullscreen(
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
    if (data->fullscreen_available &&
        data->fullscreen_image != NULL) {
        lv_obj_t *image = lv_image_create(target);
        if (image == NULL) {
            return false;
        }
        lv_image_set_src(image, data->fullscreen_image);
        lv_obj_set_size(image, 464, 464);
        lv_image_set_inner_align(image, LV_IMAGE_ALIGN_COVER);
        lv_obj_center(image);
        lv_obj_remove_flag(image, LV_OBJ_FLAG_CLICKABLE);
    }
    const char *title =
        data->fullscreen_available
            ? data->fullscreen_title
            : "Wallpaper unavailable";
    if (text(
            parent, title, UI_FONT_16,
            280, 28, 0xFFFFFF) == NULL ||
        !render_status(parent, data)) {
        return false;
    }
    register_input_events(target, callbacks, false);
    return create_hold_arc(parent);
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
    s_hold_arc = NULL;
}
