#include "ui_menu_codex_usage.h"

#include <stdio.h>
#include <string.h>
#include "app_bridge.h"
#include "ui_helpers.h"
#include "ui_notify.h"

/* Monochrome Codex face geometry, owned only by the MenuHost view. */
static lv_obj_t *s_face, *s_bar, *s_title, *s_demo, *s_percent, *s_window;
static lv_obj_t *s_weekly, *s_tokens_title, *s_tokens, *s_status;
static lv_obj_t *s_refresh_label, *s_dots[2];
static app_ui_codex_usage_state_t s_state;
static bool s_has_state, s_pressed;
static lv_point_t s_press;
static uint32_t s_bar_target;

static esp_err_t send(app_ui_command_type_t type)
{
    app_ui_command_t c = APP_UI_COMMAND_INITIALIZER(APP_ID_CODEX_USAGE, type);
    c.payload.open_app.app_id = APP_ID_CODEX_USAGE;
    return app_ui_command_post(&c);
}

static void bar_value(void *object, int32_t value)
{
    lv_bar_set_value(object, value, LV_ANIM_OFF);
}

static void stop_bar_animation(void)
{
    if (s_bar) lv_anim_delete(s_bar, bar_value);
}

static void animate_bar(uint32_t percent)
{
    if (percent > 100U) percent = 100U;
    if (percent == s_bar_target &&
        (lv_anim_get(s_bar, bar_value) || (uint32_t)lv_bar_get_value(s_bar) == percent)) return;
    s_bar_target = percent;
    stop_bar_animation();
    lv_anim_t animation;
    lv_anim_init(&animation);
    lv_anim_set_var(&animation, s_bar);
    lv_anim_set_exec_cb(&animation, bar_value);
    lv_anim_set_values(&animation, lv_bar_get_value(s_bar), (int32_t)percent);
    lv_anim_set_duration(&animation, 220U);
    lv_anim_set_path_cb(&animation, lv_anim_path_ease_out);
    lv_anim_start(&animation);
}

static void set_label(lv_obj_t *label, const char *copy)
{
    if (strcmp(lv_label_get_text(label), copy) != 0) lv_label_set_text(label, copy);
}

static lv_obj_t *text(const char *copy, ui_font_role_t role, int32_t y, uint32_t color)
{
    lv_obj_t *label = ui_label(s_face, copy);
    lv_obj_set_width(label, 330);
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    ui_apply_font(label, role);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_align(label, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_remove_flag(label, LV_OBJ_FLAG_CLICKABLE);
    return label;
}

static void visible(lv_obj_t *object, bool show)
{
    if (show) lv_obj_remove_flag(object, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(object, LV_OBJ_FLAG_HIDDEN);
}

static void render(void)
{
    if (!s_face) return;
    bool quota = !s_has_state || s_state.page == 0;
    set_label(s_title, lv_i18n_get(LV_I18N_APPS_CODEX_TITLE));
    char copy[128];
    set_label(s_demo, lv_i18n_get(LV_I18N_APPS_DEMO));
    bool quota_available = s_has_state && s_state.status <= 1;
    if (quota_available) {
        unsigned long percent = s_state.session_percent > 100U ? 100U : s_state.session_percent;
        snprintf(copy, sizeof(copy), "%lu%%", percent);
        if (quota) animate_bar((uint32_t)percent);
    } else {
        snprintf(copy, sizeof(copy), "--%%");
        stop_bar_animation();
        lv_bar_set_value(s_bar, 0, LV_ANIM_OFF);
        s_bar_target = 0;
    }
    set_label(s_percent, copy);
    set_label(s_window, lv_i18n_get(LV_I18N_APPS_CURRENT_WINDOW));
    if (quota_available)
        snprintf(copy, sizeof(copy), "%s %lu%%", lv_i18n_get(LV_I18N_APPS_WEEKLY),
                 (unsigned long)(s_state.weekly_percent > 100U ? 100U : s_state.weekly_percent));
    else copy[0] = '\0';
    set_label(s_weekly, copy);
    set_label(s_tokens_title, lv_i18n_get(LV_I18N_APPS_TODAY_TOKENS));
    char token_text[sizeof(s_state.token_text) + 1];
    memcpy(token_text, s_state.token_text, sizeof(s_state.token_text));
    token_text[sizeof(s_state.token_text)] = '\0';
    set_label(s_tokens, s_has_state && s_state.has_today && s_state.status <= 1 ?
                        token_text : lv_i18n_get(LV_I18N_APPS_NO_DATA));
    lv_i18n_key_t status = !s_has_state ? LV_I18N_APPS_LOADING :
        s_state.status == 0 ? LV_I18N_APPS_READY :
        s_state.status == 1 ? LV_I18N_APPS_PARTIAL :
        s_state.status == 2 ? LV_I18N_APPS_LOGIN_REQUIRED : LV_I18N_APPS_UNAVAILABLE;
    bool normal = s_has_state && s_state.status == 0;
    set_label(s_status, normal ? "" : lv_i18n_get(status));
    visible(s_status, !normal && (quota || !s_has_state || s_state.status >= 2 || s_state.has_today));
    set_label(s_refresh_label, lv_i18n_get(LV_I18N_APPS_REFRESH));
    lv_obj_center(s_refresh_label);
    visible(s_bar, quota && quota_available);
    if (!quota) stop_bar_animation();
    visible(s_percent, quota);
    visible(s_window, quota);
    visible(s_weekly, quota && normal);
    visible(s_tokens_title, !quota);
    visible(s_tokens, !quota);
    for (unsigned i = 0; i < 2; ++i) {
        lv_obj_t *dot = lv_obj_get_child(s_dots[i], 0);
        lv_color_t color = lv_color_hex(i == (quota ? 0U : 1U) ? 0xFFFFFF : 0x5A5A5A);
        if (lv_color_to_u32(lv_obj_get_style_bg_color(dot, 0)) != lv_color_to_u32(color))
            lv_obj_set_style_bg_color(dot, color, 0);
    }
}

void ui_menu_codex_usage_state(const app_ui_msg_t *message)
{
    if (!s_face || !message || message->version != APP_UI_MSG_VERSION ||
        message->size != sizeof(*message) || message->app_id != APP_ID_CODEX_USAGE ||
        message->type != APP_UI_STATE_CODEX_USAGE) return;
    s_state = message->payload.codex_usage;
    s_has_state = true;
    render();
}

static void action(lv_event_t *event)
{
    if (!s_face || !ui_menu_host_active()) return;
    send((app_ui_command_type_t)(uintptr_t)lv_event_get_user_data(event));
}

/* Hardware disables LVGL gesture recognition. Measure only this face's pointer
 * movement; vertical drags remain available to the enclosing Home/Sheet. */
static void pointer(lv_event_t *event)
{
    if (!s_face || !ui_menu_host_active()) { s_pressed = false; return; }
    lv_indev_t *indev = lv_indev_active();
    switch (lv_event_get_code(event)) {
    case LV_EVENT_PRESSED:
        s_pressed = indev && lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER;
        if (s_pressed) lv_indev_get_point(indev, &s_press);
        break;
    case LV_EVENT_RELEASED:
        if (s_pressed && indev) {
            lv_point_t point;
            lv_indev_get_point(indev, &point);
            int32_t dx = point.x - s_press.x;
            int32_t dy = point.y - s_press.y;
            int32_t ax = dx < 0 ? -dx : dx;
            int32_t ay = dy < 0 ? -dy : dy;
            if (ax >= 42 && ax > ay * 2)
                send(dx < 0 ? APP_UI_CMD_CODEX_USAGE_NEXT_PAGE :
                              APP_UI_CMD_CODEX_USAGE_PREVIOUS_PAGE);
        }
        s_pressed = false;
        break;
    case LV_EVENT_PRESS_LOST:
    case LV_EVENT_INDEV_RESET:
    case LV_EVENT_CANCEL:
        s_pressed = false;
        break;
    default: break;
    }
}

static esp_err_t build(lv_obj_t *parent)
{
    memset(&s_state, 0, sizeof(s_state));
    s_has_state = s_pressed = false;
    s_bar_target = 0;
    s_face = lv_obj_create(parent);
    lv_obj_remove_style_all(s_face);
    ui_style_screen(s_face);
    int32_t width = lv_display_get_horizontal_resolution(NULL);
    int32_t height = lv_display_get_vertical_resolution(NULL);
    int32_t size = (width < height ? width : height) - 2;
    lv_obj_set_size(s_face, size, size);
    lv_obj_center(s_face);
    lv_obj_remove_flag(s_face, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_face, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(s_face, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_face, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_face, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(s_face, pointer, LV_EVENT_ALL, NULL);
    s_title = text("", UI_FONT_ROLE_TITLE, 60, 0xFFFFFF);
    ui_i18n_tag(s_title, LV_I18N_APPS_CODEX_TITLE, UI_FONT_ROLE_TITLE);
    s_demo = text("", UI_FONT_ROLE_CAPTION, 409, 0x808080);
    ui_i18n_tag(s_demo, LV_I18N_APPS_DEMO, UI_FONT_ROLE_CAPTION);
    s_bar = lv_bar_create(s_face);
    lv_obj_remove_style_all(s_bar);
    lv_obj_set_size(s_bar, 240, 6);
    lv_obj_align(s_bar, LV_ALIGN_TOP_MID, 0, 267);
    lv_obj_remove_flag(s_bar, LV_OBJ_FLAG_CLICKABLE);
    lv_bar_set_range(s_bar, 0, 100);
    lv_bar_set_value(s_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_radius(s_bar, 3, LV_PART_MAIN);
    lv_obj_set_style_radius(s_bar, 3, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_bar, lv_color_hex(0x3A3A3A), LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_bar, lv_color_white(), LV_PART_INDICATOR);
    s_percent = text("", UI_FONT_ROLE_MENU_TITLE, 167, 0xFFFFFF);
    s_window = text("", UI_FONT_ROLE_CAPTION, 226, 0xA0A0A0);
    ui_i18n_tag(s_window, LV_I18N_APPS_CURRENT_WINDOW, UI_FONT_ROLE_CAPTION);
    s_weekly = text("", UI_FONT_ROLE_CAPTION, 299, 0xD0D0D0);
    s_tokens_title = text("", UI_FONT_ROLE_CAPTION, 229, 0xA0A0A0);
    ui_i18n_tag(s_tokens_title, LV_I18N_APPS_TODAY_TOKENS, UI_FONT_ROLE_CAPTION);
    s_tokens = text("", UI_FONT_ROLE_MENU_TITLE, 166, 0xFFFFFF);
    s_status = text("", UI_FONT_ROLE_CAPTION, 299, 0xA0A0A0);
    lv_obj_t *refresh = ui_button(s_face, LV_I18N_APPS_REFRESH, action,
                                 (void *)(uintptr_t)APP_UI_CMD_CODEX_USAGE_REFRESH);
    lv_obj_set_size(refresh, 168, 56);
    lv_obj_align(refresh, LV_ALIGN_TOP_MID, 0, 342);
    lv_obj_set_style_radius(refresh, 28, 0);
    lv_obj_set_style_shadow_width(refresh, 0, 0);
    lv_obj_set_style_border_width(refresh, 0, 0);
    lv_obj_set_style_pad_all(refresh, 0, 0);
    lv_obj_set_style_bg_color(refresh, lv_color_white(), 0);
    lv_obj_set_style_bg_color(refresh, lv_color_hex(0xCCCCCC), LV_STATE_PRESSED);
    s_refresh_label = lv_obj_get_child(refresh, 0);
    lv_obj_set_width(s_refresh_label, 136);
    lv_label_set_long_mode(s_refresh_label, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(s_refresh_label, LV_TEXT_ALIGN_CENTER, 0);
    ui_apply_font(s_refresh_label, UI_FONT_ROLE_BODY);
    ui_i18n_tag(s_refresh_label, LV_I18N_APPS_REFRESH, UI_FONT_ROLE_BODY);
    lv_obj_set_style_text_color(s_refresh_label, lv_color_black(), 0);
    /* Small visible indicators with 44 px tap targets preserve page navigation. */
    for (unsigned i = 0; i < 2; ++i) {
        s_dots[i] = lv_button_create(s_face);
        lv_obj_remove_style_all(s_dots[i]);
        lv_obj_set_size(s_dots[i], 44, 44);
        lv_obj_align(s_dots[i], LV_ALIGN_BOTTOM_MID, i ? 22 : -22, -8);
        lv_obj_add_event_cb(s_dots[i], action, LV_EVENT_CLICKED,
            (void *)(uintptr_t)(i ? APP_UI_CMD_CODEX_USAGE_NEXT_PAGE :
                                   APP_UI_CMD_CODEX_USAGE_PREVIOUS_PAGE));
        lv_obj_t *dot = lv_obj_create(s_dots[i]);
        lv_obj_remove_style_all(dot);
        lv_obj_set_size(dot, 7, 7);
        lv_obj_align(dot, LV_ALIGN_CENTER, 0, 7);
        lv_obj_remove_flag(dot, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    }
    render();
    send(APP_UI_CMD_OPEN_APP);
    send(APP_UI_CMD_REQUEST_STATE);
    return ESP_OK;
}

static void destroy(void)
{
    if (!s_face) return;
    stop_bar_animation();
    lv_obj_remove_event_cb(s_face, pointer);
    lv_obj_remove_event_cb(lv_obj_get_parent(s_refresh_label), action);
    for (unsigned i = 0; i < 2; ++i) lv_obj_remove_event_cb(s_dots[i], action);
    send(APP_UI_CMD_CLOSE_APP);
    s_face = s_bar = s_title = s_demo = s_percent = s_window = NULL;
    s_weekly = s_tokens_title = s_tokens = s_status = s_refresh_label = NULL;
    s_dots[0] = s_dots[1] = NULL;
    s_has_state = s_pressed = false;
    memset(&s_state, 0, sizeof(s_state));
}

static void notify(int id, const void *data)
{
    (void)data;
    if (!s_face || id != UI_NOTIFY_LANG_CHANGED) return;
    ui_retranslate(s_face);
    ui_apply_font(s_demo, UI_FONT_ROLE_CAPTION);
    ui_apply_font(s_percent, UI_FONT_ROLE_MENU_TITLE);
    ui_apply_font(s_weekly, UI_FONT_ROLE_CAPTION);
    ui_apply_font(s_tokens, UI_FONT_ROLE_MENU_TITLE);
    ui_apply_font(s_status, UI_FONT_ROLE_CAPTION);
    render();
}

const ui_menu_view_t ui_menu_codex_usage_view = {
    .build = build, .destroy = destroy, .notify = notify
};
