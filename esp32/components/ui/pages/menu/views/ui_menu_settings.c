#include "ui_menu_views.h"
#include "ui_language.h"
#include "ui_notify.h"
#include "ui_icons.h"
#include "svc_device_info.h"
#include "svc_settings.h"
#include "ui_modal.h"
#include "svc_apps.h"
#include "ui_transfer_layout.h"
#include <stdint.h>
#include <stdio.h>

#define ROW_COLOR 0x15171A
#define PRESS_COLOR 0x34373C
#define TEXT_COLOR 0xEDF0F4
#define SECONDARY_COLOR 0x999FA9

typedef enum { SETTINGS, LANGUAGE, RESET, INTERACTIONS, ACTIONS, CLEAR, VERSION_INFO, LOCK_TIMEOUT } settings_page_t;
static settings_page_t s_page;
static lv_obj_t *s_list, *s_arc, *s_language_note, *s_error;
static lv_obj_t *s_pair_note;
static const ui_menu_view_t version_view;
static const ui_menu_view_t lock_timeout_view;
/* 隐藏硬件测试页：版本页连点「固件」行，间隔不超过 HWTEST_TAP_GAP_MS，满 HWTEST_TAPS 次进入。 */
#define HWTEST_TAPS 10
#define HWTEST_TAP_GAP_MS 1500
static uint8_t s_fw_taps;
static uint32_t s_fw_tap_tick;
#define LOCK_CHOICES 5
static const int lock_seconds[LOCK_CHOICES] = {30, 60, 120, 300, 0}; /* 0 为从不 */
static const lv_i18n_key_t lock_names[LOCK_CHOICES] = {
    LV_I18N_LOCK_TIME_30S, LV_I18N_LOCK_TIME_1M, LV_I18N_LOCK_TIME_2M, LV_I18N_LOCK_TIME_5M,
    LV_I18N_LOCK_TIME_NEVER
};
static lv_obj_t *s_lock_note, *s_lock_current[LOCK_CHOICES];
static lv_obj_t *s_current[LV_I18N_LANG_COUNT];
static lv_timer_t *s_arc_timer;
static int32_t s_settings_scroll;
static const ui_menu_view_t *s_pending_view;
static const ui_menu_view_t reset_view;
static const ui_menu_view_t interaction_view, action_view, clear_view;
static svc_settings_gesture_t s_gesture;
static lv_obj_t *s_action_current[SVC_ACTION_COUNT];
static const lv_i18n_key_t gesture_names[SVC_GESTURE_COUNT] = {
    LV_I18N_INTERACTION_DOUBLE, LV_I18N_INTERACTION_LONG, LV_I18N_INTERACTION_HOLD
};
static const lv_i18n_key_t action_names[SVC_ACTION_COUNT] = {
    LV_I18N_INTERACTION_DELETE, LV_I18N_INTERACTION_LOCK, LV_I18N_INTERACTION_GIF,
    LV_I18N_INTERACTION_NONE
};
static const lv_i18n_key_t native_names[LV_I18N_LANG_COUNT] = {
    [LV_I18N_LANG_EN] = LV_I18N_LANG_NATIVE_EN,
    [LV_I18N_LANG_ZH] = LV_I18N_LANG_NATIVE_ZH,
    [LV_I18N_LANG_JA] = LV_I18N_LANG_NATIVE_JA,
    [LV_I18N_LANG_KO] = LV_I18N_LANG_NATIVE_KO,
};

static lv_obj_t *text(lv_obj_t *parent, lv_i18n_key_t key, ui_font_role_t role)
{
    lv_obj_t *label = ui_i18n_label(parent, key);
    ui_i18n_tag(label, key, role);
    ui_apply_font(label, role);
    lv_obj_set_style_text_color(label, lv_color_hex(TEXT_COLOR), 0);
    lv_obj_remove_flag(label, LV_OBJ_FLAG_CLICKABLE);
    return label;
}

static void navigate(void *unused)
{
    (void)unused;
    const ui_menu_view_t *view = s_pending_view;
    s_pending_view = NULL;
    if (view && ui_menu_host_active()) ui_menu_host_push(view);
}

static void open_view(lv_event_t *e)
{
    if (s_pending_view) return;
    s_pending_view = lv_event_get_user_data(e);
    if (lv_async_call(navigate, NULL) != LV_RESULT_OK) s_pending_view = NULL;
}

static void arc_hide(lv_timer_t *timer)
{
    lv_obj_set_style_opa(s_arc, LV_OPA_TRANSP, 0);
    lv_timer_pause(timer);
}

static void scroll_changed(lv_event_t *e)
{
    (void)e;
    int32_t position = lv_obj_get_scroll_y(s_list);
    if (s_page == SETTINGS) s_settings_scroll = LV_MAX(0, position);
    if (!s_arc) return;
    int32_t maximum = position + lv_obj_get_scroll_bottom(s_list);
    if (maximum <= 0) {
        lv_obj_set_style_opa(s_arc, LV_OPA_TRANSP, 0);
        return;
    }
    int32_t height = lv_obj_get_height(s_list);
    int32_t length = LV_MAX(14, 90 * height / (height + maximum));
    int32_t start = 315 + (90 - length) * LV_CLAMP(0, position, maximum) / maximum;
    lv_arc_set_angles(s_arc, start % 360, (start + length) % 360);
    lv_obj_set_style_opa(s_arc, LV_OPA_COVER, 0);
    lv_timer_reset(s_arc_timer);
    lv_timer_resume(s_arc_timer);
}

static void make_list(lv_obj_t *parent, lv_i18n_key_t title, bool language)
{
    s_list = lv_obj_create(parent);
    lv_obj_remove_style_all(s_list);
    lv_obj_set_size(s_list, 466, 402);
    lv_obj_set_pos(s_list, 0, 64);
    lv_obj_set_scroll_dir(s_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(s_list, LV_OBJ_FLAG_SCROLL_CHAIN_VER | LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_left(s_list, language ? 60 : 46, 0);
    lv_obj_set_style_pad_right(s_list, language ? 60 : 46, 0);
    lv_obj_set_style_pad_row(s_list, 8, 0);
    lv_obj_set_style_pad_bottom(s_list, language ? 48 : 130, 0);
    lv_obj_t *label = text(s_list, title, UI_FONT_ROLE_TITLE);
    lv_obj_set_width(label, lv_pct(100));
    lv_obj_set_height(label, 52);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);

    s_arc = lv_arc_create(parent);
    lv_obj_set_size(s_arc, 454, 454);
    lv_obj_center(s_arc);
    lv_obj_remove_style(s_arc, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(s_arc, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_arc_set_bg_angles(s_arc, 315, 45);
    lv_obj_set_style_arc_width(s_arc, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_arc, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s_arc, lv_color_hex(0x2B2F36), LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_arc, lv_color_hex(0xB6BECA), LV_PART_INDICATOR);
    lv_obj_set_style_opa(s_arc, LV_OPA_TRANSP, 0);
    s_arc_timer = lv_timer_create(arc_hide, 1100, NULL);
    lv_timer_pause(s_arc_timer);
    lv_obj_add_event_cb(s_list, scroll_changed, LV_EVENT_SCROLL, NULL);
}

static lv_obj_t *panel(lv_obj_t *parent, int height, bool clickable)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, lv_pct(100), height);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CHECKABLE);
    if (!clickable) lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(row, 22, 0);
    lv_obj_set_style_bg_color(row, lv_color_hex(ROW_COLOR), 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(row, lv_color_hex(PRESS_COLOR), LV_STATE_PRESSED);
    return row;
}

static lv_obj_t *icon(lv_obj_t *parent, const char *glyph, uint32_t color, const lv_font_t *font)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, glyph);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_remove_flag(label, LV_OBJ_FLAG_CLICKABLE);
    return label;
}

static lv_obj_t *settings_row(lv_i18n_key_t key, const char *glyph, uint32_t color,
                              const ui_menu_view_t *view)
{
    lv_obj_t *row = panel(s_list, 84, view != NULL);
    lv_obj_t *symbol = icon(row, glyph, color, view==&ui_menu_pairing_view?&ui_font_iconfont48:&ui_font_settings48);
    lv_obj_align(symbol, LV_ALIGN_LEFT_MID, 17, 0);
    lv_obj_t *label = text(row, key, UI_FONT_ROLE_MENU_ITEM);
    lv_obj_align(label, LV_ALIGN_LEFT_MID, 82, 0);
    if (view) {
        lv_obj_t *arrow = icon(row, UI_ICON_RIGHT, SECONDARY_COLOR, &ui_font_settings28);
        lv_obj_align(arrow, LV_ALIGN_RIGHT_MID, -16, 0);
        lv_obj_set_width(label, 246);
        lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_add_event_cb(row, open_view, LV_EVENT_CLICKED, (void *)view);
    }
    return row;
}

static void language_refresh(void)
{
    if (s_language_note) {
        lv_label_set_text(s_language_note, _(native_names[lv_i18n_get_lang()]));
        ui_apply_font(s_language_note, UI_FONT_ROLE_CAPTION);
    }
    for (unsigned i = 0; i < LV_I18N_LANG_COUNT; ++i) {
        if (!s_current[i]) continue;
        if (i == lv_i18n_get_lang()) lv_obj_remove_flag(s_current[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_current[i], LV_OBJ_FLAG_HIDDEN);
    }
}

static void language_selected(lv_event_t *e)
{
    lv_i18n_lang_t language = (lv_i18n_lang_t)(intptr_t)lv_event_get_user_data(e);
    esp_err_t result = ui_language_set(language);
    if (s_error) lv_label_set_text(s_error, result == ESP_OK ? "" : _(LV_I18N_SETTINGS_SAVE_FAILED));
    language_refresh();
}

static void pairing_refresh(void)
{
    svc_apps_connection_t connection={0};
    svc_apps_connection_get(&connection);
    if(s_pair_note) lv_label_set_text(s_pair_note,_(connection.bonded?LV_I18N_PAIR_BOUND:LV_I18N_PAIR_UNBOUND));
}

static void lock_timeout_refresh(void)
{
    int selected = svc_settings_lock_timeout_get();
    for (unsigned i = 0; i < LOCK_CHOICES; ++i) {
        if (selected == lock_seconds[i] && s_lock_note) {
            lv_label_set_text(s_lock_note, _(lock_names[i]));
            ui_apply_font(s_lock_note, UI_FONT_ROLE_CAPTION);
        }
        if (!s_lock_current[i]) continue;
        if (selected == lock_seconds[i]) lv_obj_remove_flag(s_lock_current[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_lock_current[i], LV_OBJ_FLAG_HIDDEN);
    }
}

static void lock_timeout_selected(lv_event_t *e)
{
    esp_err_t err = svc_settings_lock_timeout_set((int)(intptr_t)lv_event_get_user_data(e));
    lv_label_set_text(s_error, err == ESP_OK ? "" : _(LV_I18N_SETTINGS_SAVE_FAILED));
    lock_timeout_refresh();
}

static esp_err_t lock_timeout_build(lv_obj_t *parent)
{
    s_page = LOCK_TIMEOUT;
    make_list(parent, LV_I18N_SETTINGS_LOCK_TIMEOUT, true);
    for (unsigned i = 0; i < LOCK_CHOICES; ++i) {
        lv_obj_t *row = panel(s_list, 64, true);
        lv_obj_add_event_cb(row, lock_timeout_selected, LV_EVENT_CLICKED, (void *)(intptr_t)lock_seconds[i]);
        lv_obj_t *label = text(row, lock_names[i], UI_FONT_ROLE_MENU_ITEM);
        lv_obj_align(label, LV_ALIGN_LEFT_MID, 25, 0);
        s_lock_current[i] = text(row, LV_I18N_SETTINGS_CURRENT, UI_FONT_ROLE_CAPTION);
        lv_obj_set_style_text_color(s_lock_current[i], lv_color_hex(SECONDARY_COLOR), 0);
        lv_obj_align(s_lock_current[i], LV_ALIGN_RIGHT_MID, -25, 0);
    }
    s_error = ui_label(s_list, "");
    ui_apply_font(s_error, UI_FONT_ROLE_CAPTION);
    lv_obj_set_width(s_error, lv_pct(100));
    lv_obj_set_style_text_color(s_error, lv_color_hex(0xEF9B9B), 0);
    lv_obj_set_style_text_align(s_error, LV_TEXT_ALIGN_CENTER, 0);
    lock_timeout_refresh();
    return ESP_OK;
}

static void firmware_tapped(lv_event_t *e)
{
    (void)e;
    if (s_fw_taps && lv_tick_elaps(s_fw_tap_tick) > HWTEST_TAP_GAP_MS) s_fw_taps = 0;
    s_fw_tap_tick = lv_tick_get();
    if (++s_fw_taps < HWTEST_TAPS || s_pending_view) return;
    s_fw_taps = 0;
    s_pending_view = &ui_menu_hwtest_view;
    if (lv_async_call(navigate, NULL) != LV_RESULT_OK) s_pending_view = NULL;
}

static esp_err_t version_build(lv_obj_t *parent)
{
    s_page = VERSION_INFO;
    make_list(parent, LV_I18N_SETTINGS_VERSION, true);
    s_fw_taps = 0;
    const svc_device_info_t *info = svc_device_info_get();
    const lv_i18n_key_t keys[] = {LV_I18N_VERSION_FIRMWARE, LV_I18N_VERSION_TINYRT,
        LV_I18N_VERSION_SDK};
    const char *values[] = {info->firmware_version, info->tinyrt_version,
        info->sdk_version};
    for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
        lv_obj_t *row = panel(s_list, 64, i == 0);
        if (i == 0) {
            /* 隐藏入口：按下时颜色不变，用户看不出这一行可以点。 */
            lv_obj_set_style_bg_color(row, lv_color_hex(ROW_COLOR), LV_STATE_PRESSED);
            lv_obj_add_event_cb(row, firmware_tapped, LV_EVENT_SHORT_CLICKED, NULL);
        }
        lv_obj_t *label = text(row, keys[i], UI_FONT_ROLE_MENU_ITEM);
        lv_obj_align(label, LV_ALIGN_LEFT_MID, 22, 0);
        lv_obj_set_width(label, 160);
        lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_t *value = ui_label(row, values[i] ? values[i] : "-");
        ui_apply_font(value, UI_FONT_ROLE_CAPTION);
        lv_obj_set_style_text_color(value, lv_color_hex(SECONDARY_COLOR), 0);
        lv_obj_set_width(value, 145);
        lv_label_set_long_mode(value, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_align(value, LV_ALIGN_RIGHT_MID, -22, 0);
    }
    return ESP_OK;
}

/* 48 px 月牙，两段圆弧拼成，图标字体里没有对应字形。 */
static void draw_moon(lv_event_t *event)
{
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_area_t box;
    lv_obj_get_coords(lv_event_get_target_obj(event), &box);
    lv_draw_arc_dsc_t arc;
    lv_draw_arc_dsc_init(&arc);
    arc.width = 4;
    arc.rounded = true;
    arc.color = lv_color_hex(0xAEA4FF);
    arc.radius = 20;
    arc.center = (lv_point_t){box.x1 + 24, box.y1 + 24};
    arc.start_angle = 6;
    arc.end_angle = 264;
    lv_draw_arc(layer, &arc);
    arc.center = (lv_point_t){box.x1 + 40, box.y1 + 8};
    arc.start_angle = 84;
    arc.end_angle = 186;
    lv_draw_arc(layer, &arc);
}

static lv_obj_t *moon_icon(lv_obj_t *row)
{
    lv_obj_t *moon = lv_obj_create(row);
    lv_obj_remove_style_all(moon);
    lv_obj_set_size(moon, 48, 48);
    lv_obj_remove_flag(moon, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(moon, draw_moon, LV_EVENT_DRAW_MAIN, NULL);
    return moon;
}

static void toggle_row(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != lv_event_get_current_target_obj(e)) return;
    lv_obj_t *control = lv_event_get_user_data(e);
    lv_obj_set_state(control, LV_STATE_CHECKED, !lv_obj_has_state(control, LV_STATE_CHECKED));
    lv_obj_send_event(control, LV_EVENT_VALUE_CHANGED, NULL);
}

static void screen_changed(lv_event_t *e)
{
    lv_obj_t *control = lv_event_get_target_obj(e);
    bool enabled = lv_obj_has_state(control, LV_STATE_CHECKED);
    bool sleep = (bool)(intptr_t)lv_event_get_user_data(e);
    esp_err_t err = sleep ? svc_settings_screen_off_set(enabled) : svc_settings_charge_screen_set(enabled);
    if (err != ESP_OK)
        lv_obj_set_state(control, LV_STATE_CHECKED, sleep ? svc_settings_screen_off_get() : svc_settings_charge_screen_get());
    lv_obj_t *note = lv_obj_get_user_data(control);
    lv_label_set_text(note, err != ESP_OK ? _(LV_I18N_SETTINGS_SAVE_FAILED) : sleep ? _(LV_I18N_SCREEN_OFF_HINT) : "");
    lv_obj_set_style_text_color(note, lv_color_hex(err != ESP_OK ? 0xEF9B9B : SECONDARY_COLOR), 0);
}

/* 休眠息屏平时在第二行说明用法，保存失败时换成提示。 */
static void screen_row(bool sleep)
{
    lv_obj_t *row = panel(s_list, 84, sleep);
    lv_obj_t *symbol = sleep ? moon_icon(row) : icon(row, UI_ICON_CHARGE, 0xE6C274, &ui_font_iconfont48);
    lv_obj_align(symbol, LV_ALIGN_LEFT_MID, 17, 0);
    lv_obj_t *label = text(row, sleep ? LV_I18N_SETTINGS_SCREEN_OFF : LV_I18N_SETTINGS_CHARGE_SCREEN,
                           UI_FONT_ROLE_MENU_ITEM);
    lv_obj_set_width(label, 212);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(label, LV_ALIGN_LEFT_MID, 82, sleep ? -13 : 0);
    lv_obj_t *note = sleep ? text(row, LV_I18N_SCREEN_OFF_HINT, UI_FONT_ROLE_CAPTION) : ui_label(row, "");
    if (!sleep) ui_apply_font(note, UI_FONT_ROLE_CAPTION);
    lv_obj_set_style_text_color(note, lv_color_hex(SECONDARY_COLOR), 0);
    lv_obj_set_width(note, 212);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(note, LV_ALIGN_LEFT_MID, 82, sleep ? 20 : 23);
    lv_obj_t *control = lv_switch_create(row);
    lv_obj_set_size(control, 64, 32);
    lv_obj_align(control, LV_ALIGN_RIGHT_MID, -16, 0);
    lv_obj_set_style_bg_color(control, lv_color_hex(0x34373C), LV_PART_MAIN);
    lv_obj_set_style_bg_color(control, lv_color_hex(0x1E8E3E), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_state(control, LV_STATE_CHECKED,
                     sleep ? svc_settings_screen_off_get() : svc_settings_charge_screen_get());
    lv_obj_set_user_data(control, note);
    lv_obj_add_event_cb(control, screen_changed, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)sleep);
    if (sleep) lv_obj_add_event_cb(row, toggle_row, LV_EVENT_CLICKED, control);
}

static esp_err_t settings_build(lv_obj_t *parent)
{
    s_page = SETTINGS;
    make_list(parent, LV_I18N_SETTINGS, false);
    lv_obj_t *row = settings_row(LV_I18N_SETTINGS_VERSION, UI_ICON_INFO, 0x81BAF1, &version_view);
    lv_obj_align(lv_obj_get_child(row, 1), LV_ALIGN_LEFT_MID, 82, -13);
    lv_obj_t *version = ui_label(row, "");
    lv_label_set_text_fmt(version, "v%s", svc_device_info_get()->firmware_version);
    ui_apply_font(version, UI_FONT_ROLE_CAPTION);
    lv_obj_set_style_text_color(version, lv_color_hex(SECONDARY_COLOR), 0);
    lv_obj_align(version, LV_ALIGN_LEFT_MID, 82, 20);
    row = settings_row(LV_I18N_SETTINGS_LANGUAGE, UI_ICON_LANGUAGE, 0xB79BF0, &ui_menu_language_view);
    lv_obj_align(lv_obj_get_child(row, 1), LV_ALIGN_LEFT_MID, 82, -13);
    s_language_note = ui_label(row, "");
    lv_obj_set_style_text_color(s_language_note, lv_color_hex(SECONDARY_COLOR), 0);
    lv_obj_align(s_language_note, LV_ALIGN_LEFT_MID, 82, 20);
    language_refresh();
    row = settings_row(LV_I18N_PAIR_TITLE, UI_ICON_BLUETOOTH, 0x389BFF, &ui_menu_pairing_view);
    lv_obj_align(lv_obj_get_child(row, 1), LV_ALIGN_LEFT_MID, 82, -13);
    s_pair_note = ui_label(row, "");
    lv_obj_set_style_text_color(s_pair_note, lv_color_hex(SECONDARY_COLOR), 0);
    lv_obj_align(s_pair_note, LV_ALIGN_LEFT_MID, 82, 20);
    pairing_refresh();
    screen_row(false);
    row = settings_row(LV_I18N_SETTINGS_LOCK_TIMEOUT, UI_ICON_LOCK, 0x81BAF1, &lock_timeout_view);
    lv_obj_set_style_text_font(lv_obj_get_child(row, 0), &ui_font_iconfont36, 0);
    lv_obj_align(lv_obj_get_child(row, 1), LV_ALIGN_LEFT_MID, 82, -13);
    s_lock_note = ui_label(row, "");
    lv_obj_set_style_text_color(s_lock_note, lv_color_hex(SECONDARY_COLOR), 0);
    lv_obj_align(s_lock_note, LV_ALIGN_LEFT_MID, 82, 20);
    lock_timeout_refresh();
    screen_row(true);
    settings_row(LV_I18N_SETTINGS_INTERACTION, UI_ICON_INTERACTION, 0x83C7BA, &interaction_view);
    settings_row(LV_I18N_SETTINGS_RESET, UI_ICON_RESTORE, 0xE6C274, &reset_view);
    lv_obj_update_layout(s_list);
    lv_obj_scroll_to_y(s_list, s_settings_scroll, LV_ANIM_OFF);
    scroll_changed(NULL);
    return ESP_OK;
}

static esp_err_t language_build(lv_obj_t *parent)
{
    s_page = LANGUAGE;
    make_list(parent, LV_I18N_SETTINGS_LANGUAGE, true);
    for (unsigned i = 0; i < LV_I18N_LANG_COUNT; ++i) {
        lv_obj_t *row = panel(s_list, 64, true);
        lv_obj_add_event_cb(row, language_selected, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *label = text(row, native_names[i], UI_FONT_ROLE_MENU_ITEM);
        lv_obj_align(label, LV_ALIGN_LEFT_MID, 25, 0);
        s_current[i] = text(row, LV_I18N_SETTINGS_CURRENT, UI_FONT_ROLE_CAPTION);
        lv_obj_set_style_text_color(s_current[i], lv_color_hex(SECONDARY_COLOR), 0);
        lv_obj_align(s_current[i], LV_ALIGN_RIGHT_MID, -25, 0);
    }
    s_error = ui_label(parent, "");
    ui_apply_font(s_error, UI_FONT_ROLE_CAPTION);
    lv_obj_set_style_text_color(s_error, lv_color_hex(0xEF9B9B), 0);
    lv_obj_set_width(s_error, 290);
    lv_obj_set_style_text_align(s_error, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_error, LV_ALIGN_TOP_MID, 0, 421);
    language_refresh();
    return ESP_OK;
}

static void reset_cancel(void *unused)
{
    (void)unused;
    if (ui_menu_host_active()) ui_menu_host_pop();
}

static void gesture_selected(lv_event_t *e)
{
    if (s_pending_view) return;
    s_gesture = (svc_settings_gesture_t)(intptr_t)lv_event_get_user_data(e);
    s_pending_view = &action_view;
    if (lv_async_call(navigate, NULL) != LV_RESULT_OK) s_pending_view = NULL;
}

static esp_err_t interaction_build(lv_obj_t *parent)
{
    s_page = INTERACTIONS;
    make_list(parent, LV_I18N_SETTINGS_INTERACTION, true);
    for (unsigned i = 0; i < SVC_GESTURE_COUNT; ++i) {
        lv_obj_t *row = panel(s_list, 84, true);
        lv_obj_add_event_cb(row, gesture_selected, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *label = text(row, gesture_names[i], UI_FONT_ROLE_MENU_ITEM);
        lv_obj_set_width(label, 260);
        lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_align(label, LV_ALIGN_LEFT_MID, 22, -14);
        label = text(row, action_names[svc_settings_action_get(i)], UI_FONT_ROLE_CAPTION);
        lv_obj_set_style_text_color(label, lv_color_hex(SECONDARY_COLOR), 0);
        lv_obj_align(label, LV_ALIGN_LEFT_MID, 22, 22);
        lv_obj_t *arrow = icon(row, UI_ICON_RIGHT, SECONDARY_COLOR, &ui_font_settings28);
        lv_obj_align(arrow, LV_ALIGN_RIGHT_MID, -16, 0);
    }
    lv_obj_t *hint = text(s_list, LV_I18N_INTERACTION_UNLOCK_HINT, UI_FONT_ROLE_CAPTION);
    lv_obj_set_width(hint, lv_pct(100));
    lv_obj_set_style_text_color(hint, lv_color_hex(SECONDARY_COLOR), 0);
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *clear = panel(s_list, 64, true);
    lv_obj_add_event_cb(clear, open_view, LV_EVENT_CLICKED, (void *)&clear_view);
    lv_obj_t *label = text(clear, LV_I18N_INTERACTION_CLEAR, UI_FONT_ROLE_BODY);
    lv_obj_set_style_text_color(label, lv_color_hex(0xEF9B9B), 0);
    lv_obj_center(label);
    return ESP_OK;
}

static void action_refresh(void)
{
    svc_settings_action_t selected = svc_settings_action_get(s_gesture);
    for (unsigned i = 0; i < SVC_ACTION_COUNT; ++i) {
        if (!s_action_current[i]) continue;
        bool occupied = false;
        if (i != SVC_ACTION_NONE) {
            for (unsigned gesture = 0; gesture < SVC_GESTURE_COUNT; ++gesture)
                if (gesture != (unsigned)s_gesture && svc_settings_action_get(gesture) == i)
                    occupied = true;
        }
        lv_i18n_key_t key = selected == i ? LV_I18N_SETTINGS_CURRENT : LV_I18N_INTERACTION_OCCUPIED;
        lv_label_set_text(s_action_current[i], _(key));
        ui_i18n_tag(s_action_current[i], key, UI_FONT_ROLE_CAPTION);
        lv_obj_set_style_text_color(s_action_current[i],
            lv_color_hex(selected == i ? SECONDARY_COLOR : 0xEF9B9B), 0);
        if (selected == i || occupied) lv_obj_remove_flag(s_action_current[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_action_current[i], LV_OBJ_FLAG_HIDDEN);
    }
}

static void action_selected(lv_event_t *e)
{
    svc_settings_action_t selected = (svc_settings_action_t)(intptr_t)lv_event_get_user_data(e);
    esp_err_t result = svc_settings_action_set(s_gesture, selected);
    lv_label_set_text(s_error, result == ESP_OK ? "" : _(LV_I18N_SETTINGS_SAVE_FAILED));
    action_refresh();
}

static esp_err_t action_build(lv_obj_t *parent)
{
    s_page = ACTIONS;
    make_list(parent, gesture_names[s_gesture], true);
    for (unsigned i = 0; i < SVC_ACTION_COUNT; ++i) {
        lv_obj_t *row = panel(s_list, 64, true);
        lv_obj_add_event_cb(row, action_selected, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *label = text(row, action_names[i], UI_FONT_ROLE_MENU_ITEM);
        lv_obj_set_width(label, 225);
        lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_align(label, LV_ALIGN_LEFT_MID, 22, 0);
        s_action_current[i] = text(row, LV_I18N_SETTINGS_CURRENT, UI_FONT_ROLE_CAPTION);
        lv_obj_set_style_text_color(s_action_current[i], lv_color_hex(SECONDARY_COLOR), 0);
        lv_obj_align(s_action_current[i], LV_ALIGN_RIGHT_MID, -18, 0);
    }
    s_error = text(s_list, LV_I18N_SETTINGS_SAVE_FAILED, UI_FONT_ROLE_CAPTION);
    lv_label_set_text(s_error, "");
    lv_obj_set_user_data(s_error, NULL);
    lv_obj_set_width(s_error, lv_pct(100));
    lv_obj_set_style_text_color(s_error, lv_color_hex(0xEF9B9B), 0);
    lv_obj_set_style_text_align(s_error, LV_TEXT_ALIGN_CENTER, 0);
    action_refresh();
    return ESP_OK;
}

static void clear_clicked(lv_event_t *e)
{
    bool confirm = (bool)(intptr_t)lv_event_get_user_data(e);
    if (!confirm) { lv_async_call(reset_cancel, NULL); return; }
    if (svc_settings_actions_clear() != ESP_OK) {
        lv_label_set_text(s_error, _(LV_I18N_SETTINGS_SAVE_FAILED));
        return;
    }
    lv_async_call(reset_cancel, NULL);
}

static esp_err_t clear_build(lv_obj_t *parent)
{
    s_page = CLEAR;
    ui_modal_t dialog = ui_modal_settings_confirm_create(parent,
        LV_I18N_INTERACTION_CLEAR_TITLE, NULL, LV_I18N_INTERACTION_CLEAR_DETAIL,
        LV_I18N_INTERACTION_CLEAR_CONFIRM, clear_clicked, clear_clicked, NULL);
    lv_obj_remove_event_cb(dialog.primary, clear_clicked);
    lv_obj_add_event_cb(dialog.primary, clear_clicked, LV_EVENT_CLICKED, (void *)(intptr_t)true);
    s_error = ui_label(dialog.root, "");
    ui_apply_font(s_error, UI_FONT_ROLE_CAPTION);
    lv_obj_set_style_text_color(s_error, lv_color_hex(0xEF9B9B), 0);
    lv_obj_set_width(s_error, 300);
    lv_obj_set_style_text_align(s_error, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_error, LV_ALIGN_TOP_MID, 0, 388);
    return ESP_OK;
}

static void reset_clicked(lv_event_t *e)
{
    bool confirm = (bool)(intptr_t)lv_event_get_user_data(e);
    if (!confirm) { lv_async_call(reset_cancel, NULL); return; }
    if (svc_settings_reset() != ESP_OK) {
        lv_label_set_text(s_error, _(LV_I18N_SETTINGS_RESET_FAILED));
        return;
    }
    lv_i18n_set_lang(LV_I18N_LANG_EN);
    ui_menu_host_go_home();
}

static esp_err_t reset_build(lv_obj_t *parent)
{
    s_page = RESET;
    ui_modal_t dialog = ui_modal_settings_confirm_create(parent,
        LV_I18N_SETTINGS_RESET_TITLE, NULL, LV_I18N_SETTINGS_RESET_DETAIL,
        LV_I18N_SETTINGS_RESET_CONFIRM, reset_clicked, reset_clicked, NULL);
    lv_obj_remove_event_cb(dialog.primary, reset_clicked);
    lv_obj_add_event_cb(dialog.primary, reset_clicked, LV_EVENT_CLICKED, (void *)(intptr_t)true);
    s_error = ui_label(dialog.root, "");
    ui_apply_font(s_error, UI_FONT_ROLE_CAPTION);
    lv_obj_set_width(s_error, 300);
    lv_obj_set_style_text_align(s_error, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_error, LV_ALIGN_TOP_MID, 0, 388);
    return ESP_OK;
}

static void destroy(void)
{
    lv_async_call_cancel(navigate, NULL);
    lv_async_call_cancel(reset_cancel, NULL);
    s_pending_view = NULL;
    if (s_arc_timer) lv_timer_delete(s_arc_timer);
    s_arc_timer = NULL;
    s_list = s_arc = s_language_note = s_pair_note = s_error = NULL;
    s_lock_note = NULL;
    for (unsigned i = 0; i < LOCK_CHOICES; ++i) s_lock_current[i] = NULL;
    for (unsigned i = 0; i < LV_I18N_LANG_COUNT; ++i) s_current[i] = NULL;
    for (unsigned i = 0; i < SVC_ACTION_COUNT; ++i) s_action_current[i] = NULL;
}

static void notify(int id, const void *data)
{
    (void)data;
    if (id == UI_NOTIFY_LANG_CHANGED) {
        language_refresh();
        pairing_refresh();
        lock_timeout_refresh();
        if (s_page == ACTIONS) action_refresh();
    }
}

const ui_menu_view_t ui_menu_settings_view = {.build=settings_build, .destroy=destroy, .notify=notify, .horizontal_back=true};
const ui_menu_view_t ui_menu_language_view = {.build=language_build, .destroy=destroy, .notify=notify, .horizontal_back=true};
static const ui_menu_view_t reset_view = {.build=reset_build, .destroy=destroy, .notify=notify, .horizontal_back=true};
static const ui_menu_view_t interaction_view = {.build=interaction_build, .destroy=destroy, .notify=notify, .horizontal_back=true};
static const ui_menu_view_t action_view = {.build=action_build, .destroy=destroy, .notify=notify, .horizontal_back=true};

static const ui_menu_view_t clear_view = {.build=clear_build, .destroy=destroy, .notify=notify, .horizontal_back=true};


static const ui_menu_view_t version_view = {.build=version_build, .destroy=destroy, .notify=notify, .horizontal_back=true};
static const ui_menu_view_t lock_timeout_view = {.build=lock_timeout_build, .destroy=destroy, .notify=notify, .horizontal_back=true};

static ui_transfer_widgets_t s_pair;
static lv_obj_t *s_pair_start, *s_pair_confirm;
static lv_timer_t *s_pair_timer;
static esp_err_t s_pair_error;
static bool s_pair_opened, s_pair_began, s_forget_failed;
#define PAIR_FORGET_COLOR 0xA53E48u /* 与确认页红色主按钮一致 */

static void pair_poll(lv_timer_t *timer)
{
    (void)timer;
    if(s_pair_confirm) return;
    svc_apps_connection_t c={0};
    if(s_pair_opened) svc_apps_connection_get(&c);
    bool code=c.passkey_visible;
    bool can_forget=c.bonded || s_forget_failed;
    /* 「配对成功」只用于本页刚完成的配对；已配对手机本来就连着时仍显示「已配对」。 */
    bool success=c.authenticated && s_pair_began;
    lv_label_set_text(s_pair.icon,success?UI_ICON_SUCCESS:UI_ICON_BLUETOOTH);
    lv_obj_set_style_text_color(s_pair.icon,lv_color_hex(success?0x00a870:0x389bff),0);
    lv_label_set_text(s_pair.state,_(s_pair_error!=ESP_OK?
        (s_forget_failed?LV_I18N_PAIR_FORGET_FAILED:LV_I18N_MENU_UNAVAILABLE):
        code?LV_I18N_APPS_PAIR_CODE:success?LV_I18N_PAIR_SUCCESS:
        c.pairing_open?LV_I18N_PAIR_WAIT:c.bonded?LV_I18N_PAIR_BOUND:LV_I18N_PAIR_UNBOUND));
    if(!s_pair_opened || success) lv_label_set_text(s_pair.detail,"");
    else lv_label_set_text(s_pair.detail,_(code?LV_I18N_APPS_CODE_HINT:
        c.pairing_open?LV_I18N_PAIR_CONNECT_HINT:c.bonded?LV_I18N_PAIR_BOUND_HINT:LV_I18N_PAIR_BEGIN_HINT));
    ui_transfer_pairing_layout(s_pair.state,s_pair.value,s_pair.detail,code);
    if(code) lv_label_set_text_fmt(s_pair.value,"%06lu",(unsigned long)c.passkey);
    else lv_label_set_text(s_pair.value,"");
    bool action=s_pair_opened&&!code&&!c.pairing_open&&!success;
    if(action) lv_obj_remove_flag(s_pair_start,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_pair_start,LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(lv_obj_get_child(s_pair_start,0),_(can_forget?LV_I18N_PAIR_FORGET:LV_I18N_PAIR_BEGIN));
    lv_obj_set_style_bg_color(s_pair_start,lv_color_hex(can_forget?PAIR_FORGET_COLOR:UI_MODAL_PRIMARY_COLOR),0);
    lv_obj_align(s_pair.action,LV_ALIGN_BOTTOM_MID,action?-78:0,-64);
    if(!code) lv_obj_align(s_pair.detail,LV_ALIGN_TOP_MID,0,282);
}
static void pair_leave_deferred(void *unused)
{
    (void)unused;
    if(s_pair_opened) s_pair_error=svc_apps_pairing_close();
    if(!s_pair_opened || s_pair_error==ESP_OK) {s_pair_opened=false;ui_menu_host_pop();}
    else pair_poll(NULL);
}
static void pair_back(lv_event_t *e)
{ (void)e;lv_async_call(pair_leave_deferred,NULL); }
static void pair_confirm_cancel(lv_event_t *e)
{
    (void)e;lv_obj_delete_async(s_pair_confirm);s_pair_confirm=NULL;pair_poll(NULL);
}
static void pair_confirm_accept(lv_event_t *e)
{
    (void)e;
    if(!s_pair_opened) return;
    s_pair_error=svc_apps_pairing_forget();s_forget_failed=s_pair_error!=ESP_OK;s_pair_began=false;
    pair_confirm_cancel(NULL);
}
static void pair_start(lv_event_t *e)
{
    (void)e;
    if(!s_pair_opened) return;
    svc_apps_connection_t c={0};svc_apps_connection_get(&c);
    if(c.bonded || s_forget_failed) {
        ui_modal_t m=ui_modal_settings_confirm_create(lv_obj_get_parent(s_pair.icon),
            LV_I18N_PAIR_FORGET_CONFIRM,NULL,LV_I18N_PAIR_FORGET_DETAIL,LV_I18N_PAIR_FORGET,
            pair_confirm_accept,pair_confirm_cancel,NULL);
        s_pair_confirm=m.root;
    } else {
        s_pair_error=svc_apps_pairing_begin(false);s_forget_failed=false;
        s_pair_began=s_pair_error==ESP_OK;pair_poll(NULL);
    }
}
static esp_err_t pair_build(lv_obj_t *parent)
{
    s_pair=ui_transfer_layout_create(parent,pair_back);
    lv_obj_add_flag(s_pair.bar,LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(lv_obj_get_child(s_pair.action,0),_(LV_I18N_BACK));
    lv_obj_set_style_bg_color(s_pair.action,lv_color_hex(UI_MODAL_CANCEL_COLOR),0);
    s_pair_start=ui_button(parent,LV_I18N_PAIR_BEGIN,pair_start,NULL);
    lv_obj_set_size(s_pair_start,140,56);lv_obj_align(s_pair_start,LV_ALIGN_BOTTOM_MID,78,-64);
    lv_obj_set_style_bg_color(s_pair_start,lv_color_hex(UI_MODAL_PRIMARY_COLOR),0);
    s_pair_began=s_forget_failed=false;
    s_pair_error=svc_apps_pairing_open();s_pair_opened=s_pair_error==ESP_OK;
    s_pair_timer=lv_timer_create(pair_poll,200,NULL);pair_poll(NULL);
    return s_pair_timer?ESP_OK:ESP_ERR_NO_MEM;
}
static void pair_destroy(void)
{
    lv_async_call_cancel(pair_leave_deferred,NULL);
    if(s_pair_timer) lv_timer_delete(s_pair_timer);
    s_pair_timer=NULL;s_pair_confirm=NULL;s_pair_start=NULL;
    if(s_pair_opened) svc_apps_pairing_close();
    s_pair_opened=false;
}
const ui_menu_view_t ui_menu_pairing_view={.build=pair_build,.destroy=pair_destroy,.busy=true,.block_swipe=true};
