#include "ui_menu_views.h"

#include <stdio.h>
#include <string.h>
#include "svc_codex_usage.h"
#include "ui_notify.h"

/* 合入版 Codex 表盘；样本归 svc，页码和控件生命周期归当前 View。 */
static lv_obj_t *s_face, *s_arc, *s_title, *s_plan, *s_percent, *s_window;
static lv_obj_t *s_weekly, *s_tokens_title, *s_tokens, *s_status;
static lv_obj_t *s_refresh, *s_refresh_label, *s_dots[2];
static lv_timer_t *s_arc_timer;
static svc_codex_usage_status_t s_state;
static bool s_has_state, s_pressed, s_tokens_page;
static lv_point_t s_press;
static int32_t s_arc_from, s_arc_target;
static uint32_t s_arc_started;

/* 自有 timer 插值：destroy 可直接停止，不触碰离场 screen 上的控件。 */
static void arc_tick(lv_timer_t *timer)
{
    if (timer != s_arc_timer || !s_arc) return;
    uint32_t elapsed = lv_tick_elaps(s_arc_started);
    if (elapsed >= 420U) {
        lv_arc_set_value(s_arc, s_arc_target);
        lv_timer_pause(timer);
        return;
    }
    float remaining = 1.0f - (float)elapsed / 420.0f;
    float eased = 1.0f - remaining * remaining * remaining;
    lv_arc_set_value(s_arc, (int32_t)(s_arc_from +
                     (s_arc_target - s_arc_from) * eased + 0.5f));
}

static void animate_arc(uint32_t percent)
{
    if (percent > 100U) percent = 100U;
    if ((int32_t)percent == s_arc_target) return;
    s_arc_from = lv_arc_get_value(s_arc);
    s_arc_target = (int32_t)percent;
    s_arc_started = lv_tick_get();
    lv_timer_resume(s_arc_timer);
    lv_timer_reset(s_arc_timer);
}

static lv_obj_t *text(const char *copy, ui_font_role_t role, int32_t y, uint32_t color)
{
    lv_obj_t *label = lv_label_create(s_face);
    lv_label_set_text(label, copy);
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
    s_has_state = svc_codex_usage_status_get(&s_state) == ESP_OK;
    bool quota = !s_tokens_page;
    lv_label_set_text(s_title, lv_i18n_get(LV_I18N_MENU_CODEX_USAGE));
    char copy[128];
    if (s_has_state && s_state.plan && s_state.plan[0])
        snprintf(copy, sizeof(copy), "%s / %.31s", lv_i18n_get(LV_I18N_MENU_DEMO), s_state.plan);
    else snprintf(copy, sizeof(copy), "%s", lv_i18n_get(LV_I18N_MENU_DEMO));
    lv_label_set_text(s_plan, copy);
    if (s_has_state) {
        unsigned long percent = s_state.session_percent > 100U ? 100U : s_state.session_percent;
        snprintf(copy, sizeof(copy), "%lu%%", percent);
        animate_arc((uint32_t)percent);
    } else {
        snprintf(copy, sizeof(copy), "--%%");
        animate_arc(0);
    }
    lv_label_set_text(s_percent, copy);
    lv_label_set_text(s_window, lv_i18n_get(LV_I18N_CODEX_SESSION));
    if (s_has_state)
        snprintf(copy, sizeof(copy), "%s %lu%%", lv_i18n_get(LV_I18N_CODEX_WEEKLY),
                 (unsigned long)(s_state.weekly_percent > 100U ? 100U : s_state.weekly_percent));
    else snprintf(copy, sizeof(copy), "%s", lv_i18n_get(LV_I18N_MENU_NO_DATA));
    lv_label_set_text(s_weekly, copy);
    lv_label_set_text(s_tokens_title, lv_i18n_get(LV_I18N_CODEX_TODAY_TOKENS));
    if (s_has_state && s_state.has_today) {
        if (s_state.today_tokens >= 1000000U)
            snprintf(copy, sizeof(copy), "%.1fM", (double)s_state.today_tokens / 1000000.0);
        else if (s_state.today_tokens >= 1000U)
            snprintf(copy, sizeof(copy), "%.1fk", (double)s_state.today_tokens / 1000.0);
        else snprintf(copy, sizeof(copy), "%lu", (unsigned long)s_state.today_tokens);
    } else snprintf(copy, sizeof(copy), "%s", lv_i18n_get(LV_I18N_MENU_NO_DATA));
    lv_label_set_text(s_tokens, copy);
    lv_i18n_key_t status = !s_has_state ? LV_I18N_MENU_UNAVAILABLE :
        s_state.availability == SVC_CODEX_USAGE_READY ? LV_I18N_MENU_READY :
        s_state.availability == SVC_CODEX_USAGE_PARTIAL ? LV_I18N_MENU_PARTIAL :
        s_state.availability == SVC_CODEX_USAGE_LOGIN_REQUIRED ? LV_I18N_MENU_LOGIN_REQUIRED : LV_I18N_MENU_UNAVAILABLE;
    lv_label_set_text(s_status, lv_i18n_get(status));
    lv_obj_align(s_status, LV_ALIGN_TOP_MID, 0, quota ? 340 : 264);
    lv_label_set_text(s_refresh_label, lv_i18n_get(LV_I18N_CODEX_REFRESH_DEMO));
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

static void action(lv_event_t *event)
{
    if (!s_face || !ui_menu_host_active()) return;
    /* 离场旧树保留回调；只有当前 View 的按钮才能改变当前状态。 */
    lv_obj_t *target = lv_event_get_target(event);
    if (target == s_refresh) svc_codex_usage_refresh();
    else if (target == s_dots[0]) s_tokens_page = false;
    else if (target == s_dots[1]) s_tokens_page = true;
    else return;
    render();
}

/* 硬件关闭 LVGL gesture；只测量本表盘 pointer，不拦截 Sheet 的纵向拖动。 */
static void pointer(lv_event_t *event)
{
    if (!s_face || lv_event_get_target(event) != s_face) return;
    if (!ui_menu_host_active()) { s_pressed = false; return; }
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
            if (ax >= 42 && ax > ay * 2) {
                s_tokens_page = dx < 0;
                render();
            }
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
    s_has_state = s_pressed = s_tokens_page = false;
    s_arc_target = s_arc_from = 0;
    s_arc_timer = lv_timer_create(arc_tick, 16, NULL);
    if (!s_arc_timer) return ESP_ERR_NO_MEM;
    lv_timer_pause(s_arc_timer);
    s_face = lv_obj_create(parent);
    lv_obj_remove_style_all(s_face);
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
    s_title = text("", UI_FONT_ROLE_TITLE, 42, 0xFFFFFF);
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
    s_percent = text("", UI_FONT_ROLE_MENU_TITLE, 190, 0xFFFFFF);
    s_window = text("", UI_FONT_ROLE_CAPTION, 254, 0xB9C5DC);
    s_weekly = text("", UI_FONT_ROLE_CAPTION, 300, 0xFFFFFF);
    s_tokens_title = text("", UI_FONT_ROLE_CAPTION, 154, 0xAEB8D2);
    s_tokens = text("", UI_FONT_ROLE_TITLE, 194, 0xFFFFFF);
    s_status = text("", UI_FONT_ROLE_CAPTION, 264, 0xB9C5DC);
    s_refresh = lv_button_create(s_face);
    lv_obj_set_size(s_refresh, 166, 50);
    lv_obj_align(s_refresh, LV_ALIGN_CENTER, 0, 154);
    lv_obj_set_style_radius(s_refresh, 25, 0);
    lv_obj_set_style_bg_color(s_refresh, lv_color_hex(0x2D6FE8), 0);
    lv_obj_add_event_cb(s_refresh, action, LV_EVENT_CLICKED, NULL);
    s_refresh_label = lv_label_create(s_refresh);
    ui_apply_font(s_refresh_label, UI_FONT_ROLE_CAPTION);
    lv_obj_set_style_text_color(s_refresh_label, lv_color_white(), 0);
    /* 7px 圆点配 40px 点击区，环形表盘仍是主要滑动区域。 */
    for (unsigned i = 0; i < 2; ++i) {
        s_dots[i] = lv_button_create(s_face);
        lv_obj_remove_style_all(s_dots[i]);
        lv_obj_set_size(s_dots[i], 40, 30);
        lv_obj_align(s_dots[i], LV_ALIGN_BOTTOM_MID, i ? 20 : -20, -9);
        lv_obj_add_event_cb(s_dots[i], action, LV_EVENT_CLICKED, NULL);
        lv_obj_t *dot = lv_obj_create(s_dots[i]);
        lv_obj_remove_style_all(dot);
        lv_obj_set_size(dot, 7, 7);
        lv_obj_center(dot);
        lv_obj_remove_flag(dot, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    }
    render();
    return ESP_OK;
}

static void destroy(void)
{
    if (s_arc_timer) lv_timer_delete(s_arc_timer);
    s_arc_timer = NULL;
    s_face = s_arc = s_title = s_plan = s_percent = s_window = NULL;
    s_weekly = s_tokens_title = s_tokens = s_status = s_refresh = s_refresh_label = NULL;
    s_dots[0] = s_dots[1] = NULL;
    s_has_state = s_pressed = s_tokens_page = false;
    memset(&s_state, 0, sizeof(s_state));
}

static void notify(int id, const void *data)
{
    (void)data;
    if (!s_face || id != UI_NOTIFY_LANG_CHANGED) return;
    lv_obj_t *labels[] = {s_title, s_plan, s_percent, s_window, s_weekly,
                         s_tokens_title, s_tokens, s_status, s_refresh_label};
    const ui_font_role_t roles[] = {
        UI_FONT_ROLE_TITLE, UI_FONT_ROLE_CAPTION, UI_FONT_ROLE_MENU_TITLE,
        UI_FONT_ROLE_CAPTION, UI_FONT_ROLE_CAPTION, UI_FONT_ROLE_CAPTION,
        UI_FONT_ROLE_TITLE, UI_FONT_ROLE_CAPTION, UI_FONT_ROLE_CAPTION
    };
    for (unsigned i = 0; i < sizeof(roles) / sizeof(roles[0]); ++i)
        ui_apply_font(labels[i], roles[i]);
    render();
}

const ui_menu_view_t ui_menu_codex_usage_view = {
    .build = build, .destroy = destroy, .notify = notify
};
