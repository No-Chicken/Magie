#include "ui_menu_codex_usage.h"

#include <stdio.h>
#include <string.h>
#include "app_bridge.h"
#include "ui_helpers.h"
#include "ui_notify.h"

/* Original Codex face geometry and palette, owned only by the MenuHost view. */
static lv_obj_t *s_face, *s_arc, *s_title, *s_plan, *s_percent, *s_window;
static lv_obj_t *s_weekly, *s_tokens_title, *s_tokens, *s_status;
static lv_obj_t *s_refresh_label, *s_dots[2];
static app_ui_codex_usage_state_t s_state;
static bool s_has_state, s_pressed;
static lv_point_t s_press;
static uint32_t s_arc_target;

static esp_err_t send(app_ui_command_type_t type)
{
    app_ui_command_t c = APP_UI_COMMAND_INITIALIZER(APP_ID_CODEX_USAGE, type);
    c.payload.open_app.app_id = APP_ID_CODEX_USAGE;
    return app_ui_command_post(&c);
}

static void arc_value(void *object, int32_t value)
{
    lv_arc_set_value(object, value);
}

static void animate_arc(uint32_t percent)
{
    if (percent > 100U) percent = 100U;
    if (percent == s_arc_target) return;
    s_arc_target = percent;
    lv_anim_delete(s_arc, arc_value);
    lv_anim_t animation;
    lv_anim_init(&animation);
    lv_anim_set_var(&animation, s_arc);
    lv_anim_set_exec_cb(&animation, arc_value);
    lv_anim_set_values(&animation, lv_arc_get_value(s_arc), (int32_t)percent);
    lv_anim_set_duration(&animation, 420U);
    lv_anim_set_path_cb(&animation, lv_anim_path_ease_out);
    lv_anim_start(&animation);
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
    lv_label_set_text(s_title, lv_i18n_get(LV_I18N_APPS_CODEX_TITLE));
    char copy[128];
    if (s_has_state && s_state.plan[0])
        snprintf(copy, sizeof(copy), "%s / %.31s", lv_i18n_get(LV_I18N_APPS_DEMO), s_state.plan);
    else snprintf(copy, sizeof(copy), "%s", lv_i18n_get(LV_I18N_APPS_DEMO));
    lv_label_set_text(s_plan, copy);
    if (s_has_state) {
        unsigned long percent = s_state.session_percent > 100U ? 100U : s_state.session_percent;
        snprintf(copy, sizeof(copy), "%lu%%", percent);
        animate_arc((uint32_t)percent);
    } else snprintf(copy, sizeof(copy), "--%%");
    lv_label_set_text(s_percent, copy);
    lv_label_set_text(s_window, lv_i18n_get(LV_I18N_APPS_CURRENT_WINDOW));
    if (s_has_state)
        snprintf(copy, sizeof(copy), "%s %lu%%", lv_i18n_get(LV_I18N_APPS_WEEKLY),
                 (unsigned long)(s_state.weekly_percent > 100U ? 100U : s_state.weekly_percent));
    else snprintf(copy, sizeof(copy), "%s", lv_i18n_get(LV_I18N_APPS_LOADING));
    lv_label_set_text(s_weekly, copy);
    lv_label_set_text(s_tokens_title, lv_i18n_get(LV_I18N_APPS_TODAY_TOKENS));
    char token_text[sizeof(s_state.token_text) + 1];
    memcpy(token_text, s_state.token_text, sizeof(s_state.token_text));
    token_text[sizeof(s_state.token_text)] = '\0';
    lv_label_set_text(s_tokens, s_has_state && s_state.has_today ? token_text :
                               lv_i18n_get(LV_I18N_APPS_NO_DATA));
    lv_i18n_key_t status = !s_has_state ? LV_I18N_APPS_LOADING :
        s_state.status == 0 ? LV_I18N_APPS_READY :
        s_state.status == 1 ? LV_I18N_APPS_PARTIAL :
        s_state.status == 2 ? LV_I18N_APPS_LOGIN_REQUIRED : LV_I18N_APPS_UNAVAILABLE;
    lv_label_set_text(s_status, lv_i18n_get(status));
    lv_obj_align(s_status, LV_ALIGN_TOP_MID, 0, quota ? 340 : 264);
    lv_label_set_text(s_refresh_label, lv_i18n_get(LV_I18N_APPS_REFRESH_DEMO));
    lv_obj_center(s_refresh_label);
    visible(s_arc, quota);
    visible(s_percent, quota);
    visible(s_window, quota);
    visible(s_weekly, quota);
    visible(s_tokens_title, !quota);
    visible(s_tokens, !quota);
    for (unsigned i = 0; i < 2; ++i) {
        lv_obj_t *dot = lv_obj_get_child(s_dots[i], 0);
        lv_obj_set_style_bg_color(dot, lv_color_hex(i == (quota ? 0U : 1U) ?
                                    0x68A6FF : 0x66738F), 0);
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
    s_arc_target = 0;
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
    lv_obj_set_style_bg_color(s_face, lv_color_hex(0x10162A), 0);
    lv_obj_set_style_bg_opa(s_face, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(s_face, pointer, LV_EVENT_ALL, NULL);
    s_title = text("", UI_FONT_ROLE_TITLE, 46, 0xFFFFFF);
    ui_i18n_tag(s_title, LV_I18N_APPS_CODEX_TITLE, UI_FONT_ROLE_TITLE);
    s_plan = text("", UI_FONT_ROLE_CAPTION, 88, 0xAEB8D2);
    s_arc = lv_arc_create(s_face);
    lv_obj_set_size(s_arc, 238, 238);
    lv_obj_align(s_arc, LV_ALIGN_CENTER, 0, -4);
    lv_obj_remove_style(s_arc, NULL, LV_PART_KNOB | LV_STATE_ANY);
    lv_obj_remove_flag(s_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_arc_set_range(s_arc, 0, 100);
    lv_arc_set_value(s_arc, 0);
    lv_obj_set_style_arc_width(s_arc, 16, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_arc, 16, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s_arc, lv_color_hex(0x27304D), LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_arc, lv_color_hex(0x68A6FF), LV_PART_INDICATOR);
    s_percent = text("", UI_FONT_ROLE_MENU_TITLE, 185, 0xFFFFFF);
    s_window = text("", UI_FONT_ROLE_CAPTION, 254, 0xB9C5DC);
    ui_i18n_tag(s_window, LV_I18N_APPS_CURRENT_WINDOW, UI_FONT_ROLE_CAPTION);
    s_weekly = text("", UI_FONT_ROLE_CAPTION, 300, 0xFFFFFF);
    s_tokens_title = text("", UI_FONT_ROLE_CAPTION, 154, 0xAEB8D2);
    ui_i18n_tag(s_tokens_title, LV_I18N_APPS_TODAY_TOKENS, UI_FONT_ROLE_CAPTION);
    s_tokens = text("", UI_FONT_ROLE_TITLE, 194, 0xFFFFFF);
    s_status = text("", UI_FONT_ROLE_CAPTION, 264, 0xB9C5DC);
    lv_obj_t *refresh = ui_button(s_face, LV_I18N_APPS_REFRESH_DEMO, action,
                                 (void *)(uintptr_t)APP_UI_CMD_CODEX_USAGE_REFRESH);
    lv_obj_set_size(refresh, 132, 50);
    lv_obj_align(refresh, LV_ALIGN_CENTER, 0, 154);
    lv_obj_set_style_radius(refresh, 25, 0);
    lv_obj_set_style_bg_color(refresh, lv_color_hex(0x2D6FE8), 0);
    s_refresh_label = lv_obj_get_child(refresh, 0);
    ui_apply_font(s_refresh_label, UI_FONT_ROLE_CAPTION);
    ui_i18n_tag(s_refresh_label, LV_I18N_APPS_REFRESH_DEMO, UI_FONT_ROLE_CAPTION);
    lv_obj_set_style_text_color(s_refresh_label, lv_color_white(), 0);
    /* Small visible indicators with 40 px tap targets; the ring remains the
     * dominant interaction surface instead of a row of navigation buttons. */
    for (unsigned i = 0; i < 2; ++i) {
        s_dots[i] = lv_button_create(s_face);
        lv_obj_remove_style_all(s_dots[i]);
        lv_obj_set_size(s_dots[i], 40, 30);
        lv_obj_align(s_dots[i], LV_ALIGN_BOTTOM_MID, i ? 20 : -20, -9);
        lv_obj_add_event_cb(s_dots[i], action, LV_EVENT_CLICKED,
            (void *)(uintptr_t)(i ? APP_UI_CMD_CODEX_USAGE_NEXT_PAGE :
                                   APP_UI_CMD_CODEX_USAGE_PREVIOUS_PAGE));
        lv_obj_t *dot = lv_obj_create(s_dots[i]);
        lv_obj_remove_style_all(dot);
        lv_obj_set_size(dot, 7, 7);
        lv_obj_center(dot);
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
    lv_anim_delete(s_arc, arc_value);
    lv_obj_remove_event_cb(s_face, pointer);
    lv_obj_remove_event_cb(lv_obj_get_parent(s_refresh_label), action);
    for (unsigned i = 0; i < 2; ++i) lv_obj_remove_event_cb(s_dots[i], action);
    send(APP_UI_CMD_CLOSE_APP);
    s_face = s_arc = s_title = s_plan = s_percent = s_window = NULL;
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
    ui_apply_font(s_plan, UI_FONT_ROLE_CAPTION);
    ui_apply_font(s_percent, UI_FONT_ROLE_MENU_TITLE);
    ui_apply_font(s_weekly, UI_FONT_ROLE_CAPTION);
    ui_apply_font(s_tokens, UI_FONT_ROLE_TITLE);
    ui_apply_font(s_status, UI_FONT_ROLE_CAPTION);
    render();
}

const ui_menu_view_t ui_menu_codex_usage_view = {
    .build = build, .destroy = destroy, .notify = notify
};
