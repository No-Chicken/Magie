#include "pomodoro_view.h"

#include <stddef.h>
#include <stdio.h>

#include "ui_fonts.h"

enum {
    COLOR_BACKGROUND = 0x080D18,
    COLOR_TRACK = 0x24354F,
    COLOR_CARD = 0x17243A,
    COLOR_FOCUS = 0xFF6B4A,
    COLOR_BREAK = 0x66E3FF,
    COLOR_TEXT_SECONDARY = 0xAAB8CC,
    COLOR_TASK = 0xD8E5F7,
};

static pomodoro_view_t s_legacy_view;
static lv_obj_t *s_legacy_hold_target;

static void set_settings_open(pomodoro_view_t *view, bool open);

static bool callbacks_are_valid(const pomodoro_view_callbacks_t *callbacks)
{
    return callbacks != NULL && callbacks->toggle != NULL &&
           callbacks->reset != NULL && callbacks->settings != NULL &&
           callbacks->duration != NULL && callbacks->hold_begin != NULL &&
           callbacks->hold_release != NULL &&
           callbacks->hold_cancel != NULL;
}

static void style_plain(lv_obj_t *object)
{
    lv_obj_remove_flag(object, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_border_width(object, 0, 0);
    lv_obj_set_style_pad_all(object, 0, 0);
}

static lv_obj_t *create_label(
    lv_obj_t *parent, const char *text, const lv_font_t *font,
    uint32_t color, int32_t width, int32_t y)
{
    lv_obj_t *label = lv_label_create(parent);
    if (label == NULL) {
        return NULL;
    }
    lv_label_set_text(label, text);
    lv_obj_set_width(label, width);
    lv_obj_set_height(label, font->line_height);
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(label, LV_ALIGN_TOP_MID, 0, y);
    return label;
}

static void hold_event_cb(lv_event_t *event)
{
    pomodoro_view_t *view = lv_event_get_user_data(event);
    if (view == NULL) {
        return;
    }
    if (view->settings_open) {
        view->callbacks.hold_cancel(view->callbacks.context);
        return;
    }
    switch (lv_event_get_code(event)) {
        case LV_EVENT_PRESSED:
            view->callbacks.hold_begin(view->callbacks.context);
            break;
        case LV_EVENT_RELEASED:
            view->callbacks.hold_release(view->callbacks.context);
            break;
        default:
            view->callbacks.hold_cancel(view->callbacks.context);
            break;
    }
}

static void primary_event_cb(lv_event_t *event)
{
    pomodoro_view_t *view = lv_event_get_user_data(event);
    if (view != NULL && !view->settings_open) {
        view->callbacks.toggle(view->callbacks.context);
    }
}

static void reset_event_cb(lv_event_t *event)
{
    pomodoro_view_t *view = lv_event_get_user_data(event);
    if (view != NULL && !view->settings_open) {
        view->callbacks.reset(view->callbacks.context);
    }
}

static void timer_event_cb(lv_event_t *event)
{
    pomodoro_view_t *view = lv_event_get_user_data(event);
    if (view != NULL && !view->settings_open) {
        view->callbacks.settings(true, view->callbacks.context);
        set_settings_open(view, true);
    }
}

static void register_hold_events(lv_obj_t *target, pomodoro_view_t *view)
{
    lv_obj_add_event_cb(target, hold_event_cb, LV_EVENT_PRESSED, view);
    lv_obj_add_event_cb(target, hold_event_cb, LV_EVENT_RELEASED, view);
    lv_obj_add_event_cb(target, hold_event_cb, LV_EVENT_PRESS_LOST, view);
    lv_obj_add_event_cb(target, hold_event_cb, LV_EVENT_INDEV_RESET, view);
    lv_obj_add_event_cb(target, hold_event_cb, LV_EVENT_CANCEL, view);
}

static void remove_hold_events(lv_obj_t *target, pomodoro_view_t *view)
{
    if (target != NULL && lv_obj_is_valid(target)) {
        (void)lv_obj_remove_event_cb_with_user_data(
            target, hold_event_cb, view);
    }
}

static void surface_delete_cb(lv_event_t *event)
{
    pomodoro_view_t *view = lv_event_get_user_data(event);
    if (view != NULL && lv_event_get_target(event) == view->surface) {
        *view = (pomodoro_view_t){0};
    }
}

static lv_obj_t *create_main_arc(lv_obj_t *parent)
{
    lv_obj_t *arc = lv_arc_create(parent);
    if (arc == NULL) {
        return NULL;
    }
    lv_obj_set_size(arc, 258, 258);
    lv_obj_align(arc, LV_ALIGN_TOP_MID, 0, 92);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB | LV_STATE_ANY);
    lv_arc_set_range(arc, 0, 100);
    lv_arc_set_rotation(arc, 270);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_value(arc, 100);
    lv_obj_set_style_arc_width(arc, 16, LV_PART_MAIN);
    lv_obj_set_style_arc_color(
        arc, lv_color_hex(COLOR_TRACK), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(arc, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 16, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(
        arc, lv_color_hex(COLOR_FOCUS), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(
        arc, true, LV_PART_MAIN | LV_PART_INDICATOR);
    return arc;
}

static lv_obj_t *create_hold_arc(lv_obj_t *parent)
{
    lv_obj_t *arc = lv_arc_create(parent);
    if (arc == NULL) {
        return NULL;
    }
    lv_obj_set_size(arc, 420, 420);
    lv_obj_center(arc);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB | LV_STATE_ANY);
    lv_arc_set_range(arc, 0, 100);
    lv_arc_set_rotation(arc, 270);
    lv_arc_set_value(arc, 0);
    lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 10, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(
        arc, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);
    lv_obj_add_flag(arc, LV_OBJ_FLAG_HIDDEN);
    return arc;
}

static lv_obj_t *create_button(
    lv_obj_t *parent, int32_t width, int32_t x, uint32_t color)
{
    lv_obj_t *button = lv_button_create(parent);
    if (button == NULL) {
        return NULL;
    }
    lv_obj_set_size(button, width, 52);
    lv_obj_align(button, LV_ALIGN_TOP_MID, x, 354);
    style_plain(button);
    lv_obj_set_style_radius(button, 26, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(
        button, lv_color_hex(COLOR_CARD), LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(button, 0, 0);
    return button;
}

static bool create_session_dots(pomodoro_view_t *view)
{
    for (size_t index = 0U; index < 4U; ++index) {
        lv_obj_t *dot = lv_obj_create(view->surface);
        if (dot == NULL) {
            return false;
        }
        lv_obj_set_size(dot, 9, 9);
        lv_obj_align(
            dot, LV_ALIGN_TOP_MID, ((int32_t)index * 22) - 33, 428);
        style_plain(dot);
        lv_obj_remove_flag(dot, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot, lv_color_hex(COLOR_FOCUS), 0);
        lv_obj_set_style_bg_opa(
            dot, index == 0U ? LV_OPA_COVER : LV_OPA_30, 0);
        view->dots[index] = dot;
    }
    return true;
}

static uint32_t selected_settings_seconds(const pomodoro_view_t *view)
{
    uint32_t digits[4];
    if (view == NULL) {
        return 0U;
    }
    for (size_t index = 0U; index < 4U; ++index) {
        if (view->rollers[index] == NULL ||
            !lv_obj_is_valid(view->rollers[index])) {
            return 0U;
        }
        digits[index] = lv_roller_get_selected(view->rollers[index]);
    }
    return (digits[0] * 10U + digits[1]) * 60U +
           digits[2] * 10U + digits[3];
}

static void update_settings_validity(pomodoro_view_t *view)
{
    if (view == NULL || view->settings_hint == NULL ||
        view->confirm == NULL ||
        !lv_obj_is_valid(view->settings_hint) ||
        !lv_obj_is_valid(view->confirm)) {
        return;
    }
    if (selected_settings_seconds(view) == 0U) {
        lv_label_set_text(
            view->settings_hint, "Set at least 1 second");
        lv_obj_add_state(view->confirm, LV_STATE_DISABLED);
    } else {
        lv_label_set_text(
            view->settings_hint, "Swipe digits to adjust");
        lv_obj_remove_state(view->confirm, LV_STATE_DISABLED);
    }
}

static void set_settings_open(pomodoro_view_t *view, bool open)
{
    uint32_t total_seconds;
    uint32_t minutes;
    uint32_t seconds;
    uint32_t accent;
    const uint32_t maximum_seconds = 99U * 60U + 59U;

    if (view == NULL || view->settings_overlay == NULL ||
        !lv_obj_is_valid(view->settings_overlay) ||
        view->settings_open == open) {
        return;
    }
    if (!open) {
        view->settings_open = false;
        lv_obj_add_flag(
            view->settings_overlay, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    total_seconds = view->configured_duration_seconds;
    if (total_seconds > maximum_seconds) {
        total_seconds = maximum_seconds;
    }
    minutes = total_seconds / 60U;
    seconds = total_seconds % 60U;
    accent = view->active_phase == 0U ? COLOR_FOCUS : COLOR_BREAK;
    for (size_t index = 0U; index < 4U; ++index) {
        lv_obj_set_style_bg_color(
            view->rollers[index], lv_color_hex(accent),
            LV_PART_SELECTED);
    }
    lv_obj_set_style_bg_color(
        view->confirm, lv_color_hex(accent), 0);
    lv_roller_set_selected(
        view->rollers[0], (minutes / 10U) % 10U, LV_ANIM_OFF);
    lv_roller_set_selected(
        view->rollers[1], minutes % 10U, LV_ANIM_OFF);
    lv_roller_set_selected(
        view->rollers[2], seconds / 10U, LV_ANIM_OFF);
    lv_roller_set_selected(
        view->rollers[3], seconds % 10U, LV_ANIM_OFF);
    update_settings_validity(view);
    view->settings_open = true;
    lv_obj_remove_flag(
        view->settings_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(view->settings_overlay);
}

static void settings_roller_terminal_cb(lv_event_t *event)
{
    pomodoro_view_t *view = lv_event_get_user_data(event);
    if (view != NULL && view->settings_open) {
        update_settings_validity(view);
    }
}

static void settings_cancel_event_cb(lv_event_t *event)
{
    pomodoro_view_t *view = lv_event_get_user_data(event);
    if (view == NULL || !view->settings_open) {
        return;
    }
    set_settings_open(view, false);
    view->callbacks.settings(false, view->callbacks.context);
}

static void settings_confirm_event_cb(lv_event_t *event)
{
    pomodoro_view_t *view = lv_event_get_user_data(event);
    uint32_t seconds;
    if (view == NULL || !view->settings_open) {
        return;
    }
    seconds = selected_settings_seconds(view);
    if (seconds == 0U) {
        update_settings_validity(view);
        return;
    }
    view->callbacks.duration(
        view->active_phase, seconds, view->callbacks.context);
    set_settings_open(view, false);
    view->callbacks.settings(false, view->callbacks.context);
}

static lv_obj_t *create_settings_button(
    lv_obj_t *parent, const char *text, int32_t x, uint32_t color)
{
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_t *label;
    if (button == NULL) {
        return NULL;
    }
    lv_obj_set_size(button, 124, 48);
    lv_obj_align(button, LV_ALIGN_TOP_MID, x, 234);
    style_plain(button);
    lv_obj_set_style_radius(button, 24, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_30, LV_STATE_DISABLED);
    lv_obj_set_style_shadow_width(button, 0, 0);
    label = create_label(
        button, text, UI_FONT_20, 0xFFFFFF, 112, 12);
    if (label == NULL) {
        lv_obj_delete(button);
        return NULL;
    }
    return button;
}

static lv_obj_t *create_digit_roller(
    lv_obj_t *parent, const char *options, int32_t x)
{
    lv_obj_t *roller = lv_roller_create(parent);
    if (roller == NULL) {
        return NULL;
    }
    lv_obj_set_style_text_font(roller, UI_FONT_20, LV_PART_MAIN);
    lv_obj_set_style_text_font(roller, UI_FONT_20, LV_PART_SELECTED);
    lv_obj_set_style_text_line_space(roller, 4, LV_PART_MAIN);
    lv_roller_set_options(
        roller, options, LV_ROLLER_MODE_INFINITE);
    lv_roller_set_visible_row_count(roller, 3U);
    lv_obj_set_width(roller, 54);
    lv_obj_align(roller, LV_ALIGN_TOP_MID, x, 58);
    lv_obj_set_style_border_width(roller, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(roller, 16, LV_PART_MAIN);
    lv_obj_set_style_bg_color(
        roller, lv_color_hex(COLOR_BACKGROUND), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(roller, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_text_color(
        roller, lv_color_hex(COLOR_TEXT_SECONDARY), LV_PART_MAIN);
    lv_obj_set_style_bg_color(
        roller, lv_color_hex(COLOR_FOCUS), LV_PART_SELECTED);
    lv_obj_set_style_bg_opa(
        roller, LV_OPA_COVER, LV_PART_SELECTED);
    lv_obj_set_style_text_color(
        roller, lv_color_white(), LV_PART_SELECTED);
    lv_obj_set_style_anim_duration(roller, 320U, 0);
    lv_obj_add_flag(
        roller, LV_OBJ_FLAG_SCROLL_MOMENTUM |
                    LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_set_scroll_snap_y(roller, LV_SCROLL_SNAP_CENTER);
    return roller;
}

static bool create_settings_overlay(pomodoro_view_t *view)
{
    static const char digits[] =
        "0\n1\n2\n3\n4\n5\n6\n7\n8\n9";
    static const char second_tens[] = "0\n1\n2\n3\n4\n5";
    static const int32_t roller_x[4] = {-99, -37, 37, 99};
    lv_obj_t *title;
    lv_obj_t *colon;

    view->settings_overlay = lv_obj_create(view->surface);
    if (view->settings_overlay == NULL) {
        return false;
    }
    lv_obj_set_size(view->settings_overlay, 464, 464);
    lv_obj_center(view->settings_overlay);
    style_plain(view->settings_overlay);
    lv_obj_add_flag(
        view->settings_overlay,
        LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_radius(
        view->settings_overlay, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_clip_corner(
        view->settings_overlay, true, 0);
    lv_obj_set_style_bg_color(
        view->settings_overlay,
        lv_color_hex(COLOR_BACKGROUND), 0);
    lv_obj_set_style_bg_opa(
        view->settings_overlay, LV_OPA_80, 0);

    view->settings_panel = lv_obj_create(view->settings_overlay);
    if (view->settings_panel == NULL) {
        return false;
    }
    lv_obj_set_size(view->settings_panel, 340, 300);
    lv_obj_center(view->settings_panel);
    style_plain(view->settings_panel);
    lv_obj_set_style_radius(view->settings_panel, 32, 0);
    lv_obj_set_style_bg_color(
        view->settings_panel, lv_color_hex(COLOR_CARD), 0);
    lv_obj_set_style_bg_opa(
        view->settings_panel, LV_OPA_COVER, 0);

    title = create_label(
        view->settings_panel, "Set duration", UI_FONT_28,
        0xFFFFFF, 180, 18);
    colon = create_label(
        view->settings_panel, ":", UI_FONT_28,
        0xFFFFFF, 24, 99);
    view->settings_hint = create_label(
        view->settings_panel, "Swipe digits to adjust", UI_FONT_16,
        COLOR_TEXT_SECONDARY, 240, 204);
    if (title == NULL || colon == NULL || view->settings_hint == NULL) {
        return false;
    }

    for (size_t index = 0U; index < 4U; ++index) {
        view->rollers[index] = create_digit_roller(
            view->settings_panel,
            index == 2U ? second_tens : digits,
            roller_x[index]);
        if (view->rollers[index] == NULL) {
            return false;
        }
        lv_obj_add_event_cb(
            view->rollers[index], settings_roller_terminal_cb,
            LV_EVENT_RELEASED, view);
        lv_obj_add_event_cb(
            view->rollers[index], settings_roller_terminal_cb,
            LV_EVENT_PRESS_LOST, view);
    }

    view->cancel = create_settings_button(
        view->settings_panel, "Cancel", -68, COLOR_TRACK);
    view->confirm = create_settings_button(
        view->settings_panel, "Confirm", 68, COLOR_FOCUS);
    if (view->cancel == NULL || view->confirm == NULL) {
        return false;
    }
    lv_obj_add_event_cb(
        view->cancel, settings_cancel_event_cb,
        LV_EVENT_CLICKED, view);
    lv_obj_add_event_cb(
        view->confirm, settings_confirm_event_cb,
        LV_EVENT_CLICKED, view);
    return true;
}

bool pomodoro_view_create(
    pomodoro_view_t *view,
    lv_obj_t *parent,
    const pomodoro_view_callbacks_t *callbacks)
{
    if (view == NULL || parent == NULL || !callbacks_are_valid(callbacks) ||
        view->surface != NULL) {
        return false;
    }

    *view = (pomodoro_view_t){0};
    view->callbacks = *callbacks;
    view->surface = lv_obj_create(parent);
    if (view->surface == NULL) {
        *view = (pomodoro_view_t){0};
        return false;
    }
    lv_obj_set_size(view->surface, 464, 464);
    lv_obj_center(view->surface);
    style_plain(view->surface);
    lv_obj_add_flag(view->surface, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(view->surface, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_clip_corner(view->surface, true, 0);
    lv_obj_set_style_bg_color(
        view->surface, lv_color_hex(COLOR_BACKGROUND), 0);
    lv_obj_set_style_bg_opa(view->surface, LV_OPA_COVER, 0);
    register_hold_events(view->surface, view);
    lv_obj_add_event_cb(
        view->surface, surface_delete_cb, LV_EVENT_DELETE, view);

    view->title = create_label(
        view->surface, "Pomodoro", UI_FONT_28, 0xFFFFFF, 180, 25);
    view->status = create_label(
        view->surface, "Ready to focus", UI_FONT_16,
        COLOR_FOCUS, 220, 68);
    view->main_arc = create_main_arc(view->surface);
    view->timer_hit = lv_obj_create(view->surface);
    if (view->timer_hit != NULL) {
        lv_obj_set_size(view->timer_hit, 260, 74);
        lv_obj_align(view->timer_hit, LV_ALIGN_TOP_MID, 0, 158);
        style_plain(view->timer_hit);
        lv_obj_add_flag(view->timer_hit, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_opa(view->timer_hit, LV_OPA_TRANSP, 0);
    }
    view->timer = create_label(
        view->surface, "25:00", UI_FONT_58, 0xFFFFFF, 240, 168);
    view->ordinal = create_label(
        view->surface, "Session 1 / 4", UI_FONT_16,
        COLOR_TEXT_SECONDARY, 200, 242);
    view->task = create_label(
        view->surface, "Focus task", UI_FONT_20, COLOR_TASK, 250, 278);
    view->primary = create_button(
        view->surface, 158, -34, COLOR_FOCUS);
    view->reset = create_button(view->surface, 52, 93, COLOR_CARD);
    if (view->title == NULL || view->status == NULL ||
        view->main_arc == NULL || view->timer_hit == NULL ||
        view->timer == NULL || view->ordinal == NULL ||
        view->task == NULL || view->primary == NULL ||
        view->reset == NULL) {
        goto fail;
    }

    view->primary_label = create_label(
        view->primary, "Start", UI_FONT_20, 0xFFFFFF, 120, 14);
    view->reset_arc = lv_arc_create(view->reset);
    view->reset_tip = lv_obj_create(view->reset);
    if (view->primary_label == NULL || view->reset_arc == NULL ||
        view->reset_tip == NULL) {
        goto fail;
    }
    lv_obj_set_size(view->reset_arc, 26, 26);
    lv_obj_center(view->reset_arc);
    lv_obj_remove_flag(view->reset_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_style(
        view->reset_arc, NULL, LV_PART_KNOB | LV_STATE_ANY);
    lv_arc_set_range(view->reset_arc, 0, 100);
    lv_arc_set_rotation(view->reset_arc, 45);
    lv_arc_set_value(view->reset_arc, 76);
    lv_obj_set_style_arc_opa(
        view->reset_arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(
        view->reset_arc, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(
        view->reset_arc, lv_color_hex(COLOR_TASK), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(
        view->reset_arc, true, LV_PART_INDICATOR);
    lv_obj_set_size(view->reset_tip, 6, 6);
    lv_obj_align(view->reset_tip, LV_ALIGN_CENTER, 8, -8);
    style_plain(view->reset_tip);
    lv_obj_remove_flag(view->reset_tip, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(view->reset_tip, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(
        view->reset_tip, lv_color_hex(COLOR_TASK), 0);
    lv_obj_set_style_bg_opa(view->reset_tip, LV_OPA_COVER, 0);

    lv_obj_add_event_cb(
        view->primary, primary_event_cb, LV_EVENT_CLICKED, view);
    lv_obj_add_event_cb(
        view->reset, reset_event_cb, LV_EVENT_CLICKED, view);
    lv_obj_add_event_cb(
        view->timer_hit, timer_event_cb, LV_EVENT_CLICKED, view);
    register_hold_events(view->primary, view);
    register_hold_events(view->reset, view);

    if (!create_session_dots(view)) {
        goto fail;
    }
    view->hold_arc = create_hold_arc(view->surface);
    if (view->hold_arc == NULL) {
        goto fail;
    }
    lv_obj_move_foreground(view->hold_arc);
    if (!create_settings_overlay(view)) {
        goto fail;
    }
    return true;

fail:
    pomodoro_view_destroy(view);
    return false;
}

static const char *status_text(const app_ui_pomodoro_state_t *state)
{
    if (state->phase == 1U) {
        return "Short break";
    }
    if (state->phase == 2U) {
        return "Long break";
    }
    return state->running != 0U ? "Focusing" : "Ready to focus";
}

void pomodoro_view_update(
    pomodoro_view_t *view,
    const app_ui_pomodoro_state_t *state)
{
    char time_text[16];
    char ordinal_text[24];
    uint32_t percent;
    uint32_t accent;
    uint8_t ordinal;

    if (view == NULL || state == NULL ||
        view->surface == NULL || !lv_obj_is_valid(view->surface)) {
        return;
    }

    (void)snprintf(
        time_text, sizeof(time_text), "%02lu:%02lu",
        (unsigned long)(state->remaining_seconds / 60U),
        (unsigned long)(state->remaining_seconds % 60U));
    ordinal = state->focus_ordinal;
    if (ordinal < 1U) {
        ordinal = 1U;
    } else if (ordinal > 4U) {
        ordinal = 4U;
    }
    (void)snprintf(
        ordinal_text, sizeof(ordinal_text), "Session %u / 4",
        (unsigned)ordinal);
    percent = state->duration_seconds == 0U
        ? 0U
        : (state->remaining_seconds * 100U +
           state->duration_seconds - 1U) / state->duration_seconds;
    if (percent > 100U) {
        percent = 100U;
    }
    accent = state->phase == 0U ? COLOR_FOCUS : COLOR_BREAK;

    lv_label_set_text(view->status, status_text(state));
    lv_label_set_text(view->timer, time_text);
    lv_label_set_text(view->ordinal, ordinal_text);
    lv_label_set_text(view->task, "Focus task");
    lv_label_set_text(
        view->primary_label, state->running != 0U ? "Pause" : "Start");
    lv_arc_set_value(view->main_arc, (int32_t)percent);
    lv_obj_set_style_arc_color(
        view->main_arc, lv_color_hex(accent), LV_PART_INDICATOR);
    lv_obj_set_style_text_color(view->status, lv_color_hex(accent), 0);
    lv_obj_set_style_bg_color(view->primary, lv_color_hex(accent), 0);
    for (size_t index = 0U; index < 4U; ++index) {
        lv_obj_set_style_bg_color(
            view->dots[index], lv_color_hex(accent), 0);
        lv_obj_set_style_bg_opa(
            view->dots[index],
            index < ordinal ? LV_OPA_COVER : LV_OPA_30, 0);
    }
    view->active_phase = state->phase;
    view->configured_duration_seconds = state->duration_seconds;
    pomodoro_view_set_hold_progress_owned(
        view, state->hold_active != 0U, state->hold_percent);
}

void pomodoro_view_set_hold_progress_owned(
    pomodoro_view_t *view, bool active, uint8_t percent)
{
    if (view == NULL || view->hold_arc == NULL ||
        !lv_obj_is_valid(view->hold_arc)) {
        return;
    }
    if (percent > 100U) {
        percent = 100U;
    }
    lv_arc_set_value(view->hold_arc, percent);
    if (active) {
        lv_obj_remove_flag(view->hold_arc, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(view->hold_arc);
    } else {
        lv_obj_add_flag(view->hold_arc, LV_OBJ_FLAG_HIDDEN);
    }
}

void pomodoro_view_destroy(pomodoro_view_t *view)
{
    if (view == NULL) {
        return;
    }
    if (view->surface != NULL && lv_obj_is_valid(view->surface)) {
        lv_obj_delete(view->surface);
    }
    *view = (pomodoro_view_t){0};
}

bool pomodoro_view_render_icon(lv_obj_t *parent)
{
    if (parent == NULL) {
        return false;
    }
    lv_obj_t *tile = lv_obj_create(parent);
    if (tile == NULL) {
        return false;
    }
    lv_obj_set_size(tile, 112, 112);
    lv_obj_center(tile);
    lv_obj_remove_flag(
        tile, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(tile, 34, 0);
    lv_obj_set_style_bg_color(tile, lv_color_hex(COLOR_CARD), 0);
    lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(tile, 2, 0);
    lv_obj_set_style_border_color(tile, lv_color_hex(COLOR_FOCUS), 0);
    lv_obj_set_style_pad_all(tile, 0, 0);

    lv_obj_t *ring = lv_arc_create(tile);
    if (ring == NULL) {
        goto fail;
    }
    lv_obj_set_size(ring, 58, 58);
    lv_obj_center(ring);
    lv_obj_remove_flag(ring, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_style(ring, NULL, LV_PART_KNOB | LV_STATE_ANY);
    lv_arc_set_range(ring, 0, 100);
    lv_arc_set_rotation(ring, 270);
    lv_arc_set_value(ring, 76);
    lv_obj_set_style_arc_width(
        ring, 7, LV_PART_MAIN | LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(
        ring, lv_color_hex(COLOR_TRACK), LV_PART_MAIN);
    lv_obj_set_style_arc_color(
        ring, lv_color_hex(COLOR_FOCUS), LV_PART_INDICATOR);

    lv_obj_t *leaf = lv_obj_create(tile);
    if (leaf == NULL) {
        goto fail;
    }
    lv_obj_set_size(leaf, 16, 8);
    lv_obj_align(leaf, LV_ALIGN_CENTER, 9, -34);
    lv_obj_remove_flag(
        leaf, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(leaf, 8, 0);
    lv_obj_set_style_bg_color(leaf, lv_color_hex(0x66E3A4), 0);
    lv_obj_set_style_bg_opa(leaf, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(leaf, 0, 0);
    return true;

fail:
    lv_obj_delete(tile);
    return false;
}

static void legacy_register_hold_target(lv_obj_t *parent)
{
    remove_hold_events(parent, &s_legacy_view);
    register_hold_events(parent, &s_legacy_view);
    s_legacy_hold_target = parent;
}

bool pomodoro_view_render(
    lv_obj_t *parent,
    const app_ui_pomodoro_state_t *state,
    bool settings_open,
    const pomodoro_view_callbacks_t *callbacks)
{
    if (parent == NULL || state == NULL || callbacks == NULL) {
        return false;
    }
    remove_hold_events(s_legacy_hold_target, &s_legacy_view);
    s_legacy_hold_target = NULL;
    pomodoro_view_destroy(&s_legacy_view);
    if (!pomodoro_view_create(&s_legacy_view, parent, callbacks)) {
        return false;
    }
    pomodoro_view_update(&s_legacy_view, state);
    set_settings_open(&s_legacy_view, settings_open);
    legacy_register_hold_target(parent);
    return true;
}

void pomodoro_view_set_hold_progress_legacy(
    bool active, uint8_t percent)
{
    pomodoro_view_set_hold_progress_owned(
        &s_legacy_view, active, percent);
}

void pomodoro_view_stop(void)
{
    remove_hold_events(s_legacy_hold_target, &s_legacy_view);
    s_legacy_hold_target = NULL;
    pomodoro_view_destroy(&s_legacy_view);
}
