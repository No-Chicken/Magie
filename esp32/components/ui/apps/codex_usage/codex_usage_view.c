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

static void close_cb(lv_event_t *event)
{
    const codex_usage_view_callbacks_t *callbacks = lv_event_get_user_data(event);
    callbacks->close(callbacks->context);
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
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, "< >");
    lv_obj_set_style_text_font(label, UI_FONT_38, 0);
    lv_obj_set_style_text_color(label, lv_color_white(), 0);
    lv_obj_center(label);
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
    (void)gesture_router_attach(parent, gesture_cb, (void *)callbacks);
    lv_obj_add_event_cb(parent, close_cb, LV_EVENT_LONG_PRESSED,
                        (void *)callbacks);
    return true;
}
