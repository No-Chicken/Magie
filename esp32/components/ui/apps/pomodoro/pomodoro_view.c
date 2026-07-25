#include "pomodoro_view.h"

#include <stdio.h>

#include "pomodoro_animation.h"
#include "ui_fonts.h"

static lv_obj_t *s_arc;
static lv_obj_t *s_hold_arc;
static lv_obj_t *s_hold_target;
static const pomodoro_view_callbacks_t *s_hold_callbacks;

static const char *phase_name(uint8_t phase)
{
    static const char *const names[] = {
        "Focus", "Short Break", "Long Break",
    };
    return phase < 3U ? names[phase] : "Focus";
}

static void toggle_cb(lv_event_t *event)
{
    const pomodoro_view_callbacks_t *callbacks = lv_event_get_user_data(event);
    callbacks->toggle(callbacks->context);
}

static void reset_cb(lv_event_t *event)
{
    const pomodoro_view_callbacks_t *callbacks = lv_event_get_user_data(event);
    callbacks->reset(callbacks->context);
}

static void settings_cb(lv_event_t *event)
{
    const pomodoro_view_callbacks_t *callbacks = lv_event_get_user_data(event);
    callbacks->settings(true, callbacks->context);
}

static void settings_done_cb(lv_event_t *event)
{
    const pomodoro_view_callbacks_t *callbacks = lv_event_get_user_data(event);
    callbacks->settings(false, callbacks->context);
}

static void roller_release_cb(lv_event_t *event)
{
    const pomodoro_view_callbacks_t *callbacks = lv_event_get_user_data(event);
    lv_obj_t *roller = lv_event_get_current_target(event);
    const uint32_t minutes = lv_roller_get_selected(roller) + 1U;
    const uint8_t phase = (uint8_t)(uintptr_t)lv_obj_get_user_data(roller);
    callbacks->duration(phase, minutes * 60U, callbacks->context);
}

static void hold_event_cb(lv_event_t *event)
{
    const pomodoro_view_callbacks_t *callbacks = lv_event_get_user_data(event);
    switch (lv_event_get_code(event)) {
        case LV_EVENT_PRESSED:
            callbacks->hold_begin(callbacks->context);
            break;
        case LV_EVENT_RELEASED:
            callbacks->hold_release(callbacks->context);
            break;
        default:
            callbacks->hold_cancel(callbacks->context);
            break;
    }
}

static void register_hold_events(
    lv_obj_t *target, const pomodoro_view_callbacks_t *callbacks)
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
}

static void remember_hold_target(
    lv_obj_t *target, const pomodoro_view_callbacks_t *callbacks)
{
    s_hold_target = target;
    s_hold_callbacks = callbacks;
}

static void unregister_hold_target(void)
{
    if (s_hold_target != NULL && s_hold_callbacks != NULL &&
        lv_obj_is_valid(s_hold_target)) {
        (void)lv_obj_remove_event_cb_with_user_data(
            s_hold_target, hold_event_cb, (void *)s_hold_callbacks);
    }
    s_hold_target = NULL;
    s_hold_callbacks = NULL;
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

static lv_obj_t *button(lv_obj_t *parent, const char *text, int32_t x,
                        int32_t y, lv_event_cb_t callback,
                        const pomodoro_view_callbacks_t *callbacks)
{
    lv_obj_t *object = lv_button_create(parent);
    lv_obj_set_size(object, 116, 52);
    lv_obj_align(object, LV_ALIGN_CENTER, x, y);
    lv_obj_set_style_radius(object, 26, 0);
    lv_obj_set_style_bg_color(object, lv_color_hex(0xFFB52E), 0);
    lv_obj_set_style_border_width(object, 0, 0);
    lv_obj_add_event_cb(object, callback, LV_EVENT_CLICKED, (void *)callbacks);
    lv_obj_t *label = lv_label_create(object);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, UI_FONT_16, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(0x16112B), 0);
    lv_obj_center(label);
    return object;
}

bool pomodoro_view_render_icon(lv_obj_t *parent)
{
    if (parent == NULL) {
        return false;
    }
    lv_obj_t *tile = lv_obj_create(parent);
    if (tile == NULL) return false;
    lv_obj_set_size(tile, 112, 112);
    lv_obj_center(tile);
    lv_obj_remove_flag(
        tile, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(tile, 34, 0);
    lv_obj_set_style_bg_color(tile, lv_color_hex(0x17243A), 0);
    lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(tile, 2, 0);
    lv_obj_set_style_border_color(tile, lv_color_hex(0xFF6B4A), 0);
    lv_obj_set_style_pad_all(tile, 0, 0);

    lv_obj_t *ring = lv_arc_create(tile);
    if (ring == NULL) goto fail;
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
        ring, lv_color_hex(0x24354F), LV_PART_MAIN);
    lv_obj_set_style_arc_color(
        ring, lv_color_hex(0xFF6B4A), LV_PART_INDICATOR);

    lv_obj_t *leaf = lv_obj_create(tile);
    if (leaf == NULL) goto fail;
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

static bool render_settings(lv_obj_t *parent,
                            const app_ui_pomodoro_state_t *state,
                            const pomodoro_view_callbacks_t *callbacks)
{
    lv_obj_t *title = lv_label_create(parent);
    lv_label_set_text(title, "Set duration");
    lv_obj_set_style_text_font(title, UI_FONT_28, 0);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 54);

    static const char options[] =
        "1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n11\n12\n13\n14\n15\n16\n17\n18\n19\n20\n"
        "21\n22\n23\n24\n25\n26\n27\n28\n29\n30\n31\n32\n33\n34\n35\n36\n37\n38\n39\n40\n"
        "41\n42\n43\n44\n45\n46\n47\n48\n49\n50\n51\n52\n53\n54\n55\n56\n57\n58\n59\n60";
    lv_obj_t *roller = lv_roller_create(parent);
    lv_roller_set_options(roller, options, LV_ROLLER_MODE_NORMAL);
    lv_roller_set_visible_row_count(roller, 3U);
    uint32_t minutes = state->duration_seconds / 60U;
    if (minutes < 1U) minutes = 1U;
    if (minutes > 60U) minutes = 60U;
    lv_roller_set_selected(roller, minutes - 1U, LV_ANIM_OFF);
    lv_obj_set_size(roller, 150, 190);
    lv_obj_center(roller);
    lv_obj_set_user_data(roller, (void *)(uintptr_t)state->phase);
    lv_obj_set_style_text_font(roller, UI_FONT_28, 0);
    lv_obj_add_event_cb(
        roller, roller_release_cb, LV_EVENT_RELEASED, (void *)callbacks);

    lv_obj_t *unit = lv_label_create(parent);
    lv_label_set_text(unit, "minutes");
    lv_obj_set_style_text_font(unit, UI_FONT_18, 0);
    lv_obj_set_style_text_color(unit, lv_color_hex(0xAEB4CB), 0);
    lv_obj_align(unit, LV_ALIGN_CENTER, 0, 114);
    button(parent, "Done", 0, 166, settings_done_cb, callbacks);
    return true;
}

bool pomodoro_view_render(lv_obj_t *parent,
                          const app_ui_pomodoro_state_t *state,
                          bool settings_open,
                          const pomodoro_view_callbacks_t *callbacks)
{
    if (parent == NULL || state == NULL || callbacks == NULL) {
        return false;
    }
    if (settings_open) {
        return render_settings(parent, state, callbacks);
    }
    register_hold_events(parent, callbacks);
    remember_hold_target(parent, callbacks);
    lv_obj_t *phase = lv_label_create(parent);
    lv_label_set_text(phase, phase_name(state->phase));
    lv_obj_set_style_text_font(phase, UI_FONT_22, 0);
    lv_obj_set_style_text_color(phase, lv_color_white(), 0);
    lv_obj_align(phase, LV_ALIGN_TOP_MID, 0, 42);

    s_arc = lv_arc_create(parent);
    lv_obj_set_size(s_arc, 300, 300);
    lv_obj_align(s_arc, LV_ALIGN_CENTER, 0, -6);
    lv_obj_remove_style(s_arc, NULL, LV_PART_KNOB | LV_STATE_ANY);
    lv_obj_remove_flag(s_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_arc_set_range(s_arc, 0, 100);
    lv_obj_set_style_arc_width(s_arc, 16, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_arc, 16, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s_arc, lv_color_hex(0x332B5B), LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_arc, lv_color_hex(0xFFB52E), LV_PART_INDICATOR);
    const uint32_t elapsed =
        state->duration_seconds > state->remaining_seconds
            ? state->duration_seconds - state->remaining_seconds
            : 0U;
    const int32_t percent = state->duration_seconds == 0U
        ? 0 : (int32_t)(elapsed * 100U / state->duration_seconds);
    pomodoro_animation_progress(s_arc, percent);

    char time_text[16];
    snprintf(time_text, sizeof(time_text), "%02lu:%02lu",
             (unsigned long)(state->remaining_seconds / 60U),
             (unsigned long)(state->remaining_seconds % 60U));
    lv_obj_t *time = lv_label_create(parent);
    lv_label_set_text(time, time_text);
    lv_obj_set_style_text_font(time, UI_FONT_58, 0);
    lv_obj_set_style_text_color(time, lv_color_white(), 0);
    lv_obj_center(time);

    lv_obj_t *primary =
        button(parent, state->running ? "Pause" : "Start", -66, 166,
               toggle_cb, callbacks);
    register_hold_events(primary, callbacks);
    button(parent, "Set", 66, 166, settings_cb, callbacks);
    lv_obj_t *reset = lv_label_create(parent);
    lv_label_set_text(reset, "Tap and hold the face to exit");
    lv_obj_set_style_text_font(reset, UI_FONT_12, 0);
    lv_obj_set_style_text_color(reset, lv_color_hex(0x8E93AA), 0);
    lv_obj_align(reset, LV_ALIGN_BOTTOM_MID, 0, -20);
    lv_obj_add_flag(reset, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(reset, reset_cb, LV_EVENT_CLICKED, (void *)callbacks);
    register_hold_events(reset, callbacks);
    return create_hold_arc(parent);
}

void pomodoro_view_set_hold_progress(bool active, uint8_t percent)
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

void pomodoro_view_stop(void)
{
    pomodoro_animation_stop(s_arc);
    unregister_hold_target();
    s_arc = NULL;
    s_hold_arc = NULL;
}
