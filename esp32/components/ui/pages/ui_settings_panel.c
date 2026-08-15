#include "ui_settings_panel.h"

#include <stdio.h>

#include "svc_power.h"
#include "svc_settings.h"
#include "ui_helpers.h"
#include "ui_icons.h"
#include "ui_metrics.h"

#define PANEL_BG_OPA 196
#define BTN_SIZE 80
#define BTN_COLOR 0x646464
#define BTN_X (-115)
#define BTN_BLUETOOTH_Y 80
#define BTN_POWER_Y (-80)
#define SLIDER_W 70
#define SLIDER_H 280
#define SLIDER_BRIGHT_X 10
#define SLIDER_VOLUME_X 120
#define SLIDER_ICON_Y 105
#define BATTERY_ICON_X (-25)
#define BATTERY_LABEL_X 20
#define BATTERY_Y 25
#define CHARGE_COLOR 0x36FE34

static lv_obj_t *s_battery_label;

static void brightness_cb(lv_event_t *event)
{
    lv_obj_t *slider = (lv_obj_t *)lv_event_get_target(event);
    (void)svc_settings_brightness_set(
        (int)lv_slider_get_value(slider));
}

static void volume_cb(lv_event_t *event)
{
    lv_obj_t *slider = (lv_obj_t *)lv_event_get_target(event);
    (void)svc_settings_volume_set((int)lv_slider_get_value(slider));
}

static void power_cb(lv_event_t *event)
{
    (void)event;
    svc_power_off();
}

static lv_obj_t *make_slider(
    lv_obj_t *parent, int32_t x, int32_t minimum, int32_t maximum,
    int32_t value, const char *icon, lv_event_cb_t callback)
{
    lv_obj_t *slider = lv_slider_create(parent);
    if (slider == NULL) {
        return NULL;
    }
    lv_obj_add_flag(
        slider, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_slider_set_orientation(
        slider, LV_SLIDER_ORIENTATION_VERTICAL);
    lv_slider_set_range(slider, minimum, maximum);
    lv_slider_set_value(slider, value, LV_ANIM_OFF);
    lv_obj_set_size(slider, SLIDER_W, SLIDER_H);
    lv_obj_set_align(slider, LV_ALIGN_CENTER);
    lv_obj_set_x(slider, x);
    lv_obj_set_y(slider, 0);
    lv_obj_set_style_radius(slider, 20, LV_PART_MAIN);
    lv_obj_set_style_bg_color(slider, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(
        slider, lv_color_hex(BTN_COLOR), LV_PART_MAIN);
    lv_obj_set_style_border_opa(slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(slider, 4, LV_PART_MAIN);
    lv_obj_set_style_radius(slider, 10, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(
        slider, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(slider, LV_OPA_TRANSP, LV_PART_KNOB);
    ui_disable_transition(slider, LV_PART_KNOB);
    ui_disable_transition(
        slider, LV_PART_KNOB | LV_STATE_PRESSED);
    lv_obj_add_event_cb(
        slider, callback, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t *label = lv_label_create(slider);
    if (label == NULL) {
        return NULL;
    }
    lv_label_set_text(label, icon);
    lv_obj_set_style_text_font(label, &font_icon_32, LV_PART_MAIN);
    lv_obj_set_style_text_color(
        label, lv_color_hex(BTN_COLOR), LV_PART_MAIN);
    lv_obj_set_align(label, LV_ALIGN_CENTER);
    lv_obj_set_y(label, SLIDER_ICON_Y);
    lv_obj_remove_flag(label, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(label, LV_OBJ_FLAG_EVENT_BUBBLE);
    return slider;
}

static lv_obj_t *make_icon_button(
    lv_obj_t *parent, int32_t y, const char *icon,
    lv_event_cb_t callback, bool checkable)
{
    lv_obj_t *button = lv_button_create(parent);
    if (button == NULL) {
        return NULL;
    }
    lv_obj_add_flag(button, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_size(button, BTN_SIZE, BTN_SIZE);
    lv_obj_set_align(button, LV_ALIGN_CENTER);
    lv_obj_set_x(button, BTN_X);
    lv_obj_set_y(button, y);
    lv_obj_remove_flag(button, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(
        button, lv_color_hex(BTN_COLOR), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(button, 0, LV_PART_MAIN);
    ui_disable_transition(button, LV_PART_MAIN);
    ui_disable_transition(
        button, LV_PART_MAIN | LV_STATE_PRESSED);
    ui_disable_transition(
        button, LV_PART_MAIN | LV_STATE_CHECKED);
    if (checkable) {
        lv_obj_add_flag(button, LV_OBJ_FLAG_CHECKABLE);
    }
    if (callback != NULL) {
        lv_obj_add_event_cb(
            button, callback, LV_EVENT_CLICKED, NULL);
    }

    lv_obj_t *label = lv_label_create(button);
    if (label == NULL) {
        return NULL;
    }
    lv_obj_add_flag(label, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_label_set_text(label, icon);
    lv_obj_set_style_text_font(label, &font_icon_32, LV_PART_MAIN);
    lv_obj_center(label);
    return button;
}

lv_obj_t *ui_settings_panel_create(lv_obj_t *content)
{
    if (content == NULL) {
        return NULL;
    }
    lv_obj_t *glass = lv_obj_create(content);
    if (glass == NULL) {
        return NULL;
    }
    lv_obj_set_size(glass, ui_metrics_width(), ui_metrics_height());
    lv_obj_set_align(glass, LV_ALIGN_CENTER);
    lv_obj_remove_flag(
        glass, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(glass, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_style_bg_color(glass, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(glass, PANEL_BG_OPA, LV_PART_MAIN);
    lv_obj_set_style_border_width(glass, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(glass, 0, LV_PART_MAIN);

    if (make_icon_button(
            glass, BTN_BLUETOOTH_Y, UI_ICON_BLUETOOTH,
            NULL, true) == NULL ||
        make_icon_button(
            glass, BTN_POWER_Y, UI_ICON_POWER,
            power_cb, false) == NULL ||
        make_slider(
            glass, SLIDER_BRIGHT_X, 5, 100,
            svc_settings_brightness_get(), UI_ICON_BRIGHTNESS,
            brightness_cb) == NULL ||
        make_slider(
            glass, SLIDER_VOLUME_X, 0, 100,
            svc_settings_volume_get(), UI_ICON_VOLUME,
            volume_cb) == NULL) {
        lv_obj_delete(glass);
        return NULL;
    }

    lv_obj_t *charge = lv_label_create(glass);
    if (charge == NULL) {
        lv_obj_delete(glass);
        return NULL;
    }
    lv_label_set_text(charge, UI_ICON_CHARGE);
    lv_obj_set_style_text_font(charge, &font_icon_28, LV_PART_MAIN);
    lv_obj_set_style_text_color(
        charge, lv_color_hex(CHARGE_COLOR), LV_PART_MAIN);
    lv_obj_set_align(charge, LV_ALIGN_TOP_MID);
    lv_obj_set_x(charge, BATTERY_ICON_X);
    lv_obj_set_y(charge, BATTERY_Y);

    s_battery_label = lv_label_create(glass);
    if (s_battery_label == NULL) {
        lv_obj_delete(glass);
        return NULL;
    }
    lv_label_set_text(s_battery_label, "--%");
    lv_obj_set_style_text_color(
        s_battery_label, lv_color_white(), LV_PART_MAIN);
    ui_apply_font(s_battery_label, UI_FONT_ROLE_BODY);
    lv_obj_set_align(s_battery_label, LV_ALIGN_TOP_MID);
    lv_obj_set_x(s_battery_label, BATTERY_LABEL_X);
    lv_obj_set_y(s_battery_label, BATTERY_Y);

    lv_obj_t *handle = lv_obj_create(glass);
    if (handle == NULL) {
        s_battery_label = NULL;
        lv_obj_delete(glass);
        return NULL;
    }
    lv_obj_set_size(handle, 45, 5);
    lv_obj_set_align(handle, LV_ALIGN_BOTTOM_MID);
    lv_obj_set_y(handle, -15);
    lv_obj_remove_flag(
        handle, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(
        handle, lv_color_hex(0x808080), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(handle, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(handle, 0, LV_PART_MAIN);
    return glass;
}

void ui_settings_panel_set_battery(int32_t percent)
{
    if (s_battery_label == NULL || !lv_obj_is_valid(s_battery_label)) {
        return;
    }
    char text[16];
    (void)snprintf(text, sizeof(text), "%d%%", (int)percent);
    lv_label_set_text(s_battery_label, text);
}

void ui_settings_panel_reset(void)
{
    s_battery_label = NULL;
}
