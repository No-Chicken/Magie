#include "codex_usage_view.h"

#include <stdio.h>

#include "codex_usage_animation.h"
#include "ui_fonts.h"

static void gesture_cb(ui_gesture_t direction, void *context)
{
    const codex_usage_view_callbacks_t *callbacks = context;
    callbacks->gesture(direction, callbacks->context);
}

static void refresh_cb(lv_event_t *event)
{
    const codex_usage_view_callbacks_t *callbacks = lv_event_get_user_data(event);
    callbacks->refresh(callbacks->context);
}

static lv_obj_t *s_hold_arc;
static lv_obj_t *s_hold_label;
static lv_obj_t *s_input_target;
static const codex_usage_view_callbacks_t *s_input_callbacks;
static bool s_pressed;

static void dispatch_gesture(
    const codex_usage_view_callbacks_t *callbacks)
{
    lv_indev_t *indev = lv_indev_active();
    if (callbacks == NULL || indev == NULL) return;
    const ui_gesture_t direction =
        gesture_router_decode(lv_indev_get_gesture_dir(indev));
    if (direction != UI_GESTURE_NONE) {
        gesture_cb(direction, (void *)callbacks);
    }
}

static void hold_event_cb(lv_event_t *event)
{
    const codex_usage_view_callbacks_t *callbacks = lv_event_get_user_data(event);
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

static void register_input_events(
    lv_obj_t *target, const codex_usage_view_callbacks_t *callbacks)
{
    (void)lv_obj_remove_event_cb_with_user_data(
        target, hold_event_cb, (void *)callbacks);
    lv_obj_add_event_cb(
        target, hold_event_cb, LV_EVENT_PRESSED, (void *)callbacks);
    lv_obj_add_event_cb(
        target, hold_event_cb, LV_EVENT_RELEASED, (void *)callbacks);
    lv_obj_add_event_cb(
        target, hold_event_cb, LV_EVENT_PRESS_LOST, (void *)callbacks);
    lv_obj_add_event_cb(
        target, hold_event_cb, LV_EVENT_INDEV_RESET, (void *)callbacks);
    lv_obj_add_event_cb(
        target, hold_event_cb, LV_EVENT_CANCEL, (void *)callbacks);
    lv_obj_add_event_cb(
        target, hold_event_cb, LV_EVENT_GESTURE, (void *)callbacks);
    s_input_target = target;
    s_input_callbacks = callbacks;
}

static void unregister_input_events(void)
{
    if (s_input_target != NULL && s_input_callbacks != NULL &&
        lv_obj_is_valid(s_input_target)) {
        (void)lv_obj_remove_event_cb_with_user_data(
            s_input_target, hold_event_cb, (void *)s_input_callbacks);
    }
    s_input_target = NULL;
    s_input_callbacks = NULL;
}

static lv_obj_t *text(lv_obj_t *parent, const char *copy,
                      const lv_font_t *font, int32_t y, uint32_t color)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, copy);
    lv_obj_set_width(label, 330);
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_align(label, LV_ALIGN_TOP_MID, 0, y);
    return label;
}

bool codex_usage_view_render_icon(lv_obj_t *parent)
{
    if (parent == NULL) return false;
    lv_obj_t *tile = lv_obj_create(parent);
    if (tile == NULL) return false;
    lv_obj_set_size(tile, 112, 112);
    lv_obj_center(tile);
    lv_obj_remove_flag(
        tile, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(tile, 34, 0);
    lv_obj_set_style_bg_color(tile, lv_color_hex(0x202A44), 0);
    lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(tile, 2, 0);
    lv_obj_set_style_border_color(tile, lv_color_hex(0x74A7FF), 0);

    lv_obj_t *center = lv_obj_create(tile);
    if (center == NULL) {
        lv_obj_delete(tile);
        return false;
    }
    lv_obj_set_size(center, 42, 42);
    lv_obj_center(center);
    lv_obj_remove_flag(
        center, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(center, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(center, lv_color_hex(0x74A7FF), 0);
    lv_obj_set_style_bg_opa(center, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(center, 0, 0);
    return true;
}

bool codex_usage_view_render(
    lv_obj_t *parent, const app_ui_codex_usage_state_t *state,
    const codex_usage_view_callbacks_t *callbacks)
{
    if (parent == NULL || state == NULL || callbacks == NULL) return false;
    text(parent, "Codex Usage", UI_FONT_28, 46, 0xFFFFFF);
    text(parent, state->plan, UI_FONT_16, 88, 0xAEB8D2);

    if (state->page == 0U) {
        lv_obj_t *arc = lv_arc_create(parent);
        lv_obj_set_size(arc, 238, 238);
        lv_obj_align(arc, LV_ALIGN_CENTER, 0, -4);
        lv_obj_remove_style(arc, NULL, LV_PART_KNOB | LV_STATE_ANY);
        lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
        lv_arc_set_range(arc, 0, 100);
        lv_obj_set_style_arc_width(arc, 16, LV_PART_MAIN);
        lv_obj_set_style_arc_width(arc, 16, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(arc, lv_color_hex(0x27304D), LV_PART_MAIN);
        lv_obj_set_style_arc_color(arc, lv_color_hex(0x68A6FF), LV_PART_INDICATOR);
        codex_usage_animation_arc(arc, (int32_t)state->session_percent);
        char value[24];
        snprintf(value, sizeof(value), "%lu%%",
                 (unsigned long)state->session_percent);
        text(parent, value, UI_FONT_58, 185, 0xFFFFFF);
        text(parent, "Current window", UI_FONT_18, 254, 0xB9C5DC);
        snprintf(value, sizeof(value), "Weekly %lu%%",
                 (unsigned long)state->weekly_percent);
        text(parent, value, UI_FONT_18, 300, 0xFFFFFF);
    } else {
        text(parent, "Today tokens", UI_FONT_18, 154, 0xAEB8D2);
        text(parent, state->has_today ? state->token_text : "No data",
             UI_FONT_38, 194, 0xFFFFFF);
        text(parent, state->status == 0U ? "Offline demo ready"
                                        : "Offline demo partial",
             UI_FONT_18, 264, 0xB9C5DC);
    }

    lv_obj_t *button = lv_button_create(parent);
    lv_obj_set_size(button, 132, 50);
    lv_obj_align(button, LV_ALIGN_CENTER, 0, 154);
    lv_obj_set_style_radius(button, 25, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(0x2D6FE8), 0);
    lv_obj_add_event_cb(button, refresh_cb, LV_EVENT_CLICKED, (void *)callbacks);
    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text(label, "Refresh demo");
    lv_obj_set_style_text_font(label, UI_FONT_16, 0);
    lv_obj_set_style_text_color(label, lv_color_white(), 0);
    lv_obj_center(label);
    register_input_events(parent, callbacks);

    s_hold_arc = lv_arc_create(parent);
    if (s_hold_arc == NULL) return false;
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

    s_hold_label = text(
        parent, "", UI_FONT_16, 405, 0xFFFFFF);
    lv_obj_set_width(s_hold_label, 260);
    lv_obj_add_flag(s_hold_label, LV_OBJ_FLAG_HIDDEN);
    s_pressed = false;
    return true;
}

void codex_usage_view_set_hold_progress(bool active, uint8_t percent)
{
    if (s_hold_arc == NULL || s_hold_label == NULL ||
        !lv_obj_is_valid(s_hold_arc) || !lv_obj_is_valid(s_hold_label)) {
        return;
    }
    if (percent > 100U) percent = 100U;
    if (!active) {
        lv_obj_add_flag(s_hold_arc, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_hold_label, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    char label[32];
    if (percent == 100U) {
        snprintf(label, sizeof(label), "Release to exit");
    } else {
        snprintf(label, sizeof(label), "Hold to exit %u%%", percent);
    }
    lv_arc_set_value(s_hold_arc, percent);
    lv_label_set_text(s_hold_label, label);
    lv_obj_remove_flag(s_hold_arc, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_hold_label, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_hold_arc);
    lv_obj_move_foreground(s_hold_label);
}

void codex_usage_view_stop(void)
{
    unregister_input_events();
    s_hold_arc = NULL;
    s_hold_label = NULL;
    s_pressed = false;
}
