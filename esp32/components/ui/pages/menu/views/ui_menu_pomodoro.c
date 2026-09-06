/* 合入版番茄钟视觉，使用原 MenuHost、字体角色与同步 svc 状态。 */
#include "ui_menu_views.h"
#include "svc_pomodoro.h"
#include "ui_notify.h"
#include "esp_log.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "ui_menu_pomodoro";

/* 为原 Host 的顶部手柄保留位置。 */
enum {
    BACKGROUND = 0x080D18, TRACK = 0x24354F, CARD = 0x17243A,
    FOCUS = 0xFF6B4A, BREAK = 0x66E3FF, SECONDARY = 0xAAB8CC,
    TASK = 0xD8E5F7, MAIN_OFFSET = 18,
    FRAME_MS = 40, POLL_MS = 200, ARC_ANIM_MS = 180,
};

static struct {
    lv_obj_t *surface, *title, *status, *arc, *timer, *timer_hit;
    lv_obj_t *ordinal, *task, *primary, *primary_label, *reset, *dots[4];
    lv_obj_t *panel, *settings_title, *hint, *digits[4], *save, *save_label;
    lv_obj_t *cancel, *cancel_label, *colon;
    lv_timer_t *poll;
    svc_pomodoro_status_t state;
    bool has_state, editing, arc_initialized, arc_animating;
    int32_t arc_target, arc_from;
    uint32_t arc_started, last_poll;
} s;

static const ui_menu_view_t duration_view;

static void plain(lv_obj_t *obj)
{
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
}

static void font(lv_obj_t *obj, ui_font_role_t role)
{
    if (!obj) return;
    ui_apply_font(obj, role);
    lv_obj_set_height(obj, ui_font_get(role)->font->line_height);
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, ui_font_role_t role,
                       uint32_t color, int32_t width, int32_t y)
{
    lv_obj_t *obj = lv_label_create(parent);
    lv_label_set_text(obj, text);
    lv_obj_set_width(obj, width);
    font(obj, role);
    lv_label_set_long_mode(obj, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(obj, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(obj, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

static lv_obj_t *button(lv_obj_t *parent, int32_t width, int32_t height,
                        int32_t x, int32_t y, uint32_t color,
                        lv_event_cb_t callback)
{
    lv_obj_t *obj = lv_button_create(parent);
    plain(obj);
    lv_obj_set_size(obj, width, height);
    lv_obj_align(obj, LV_ALIGN_TOP_MID, x, y);
    lv_obj_set_style_radius(obj, height / 2, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_30, LV_STATE_DISABLED);
    lv_obj_set_style_bg_color(obj, lv_color_hex(TRACK), LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    lv_obj_add_event_cb(obj, callback, LV_EVENT_CLICKED, NULL);
    return obj;
}

static void progress(int32_t value)
{
    if (s.arc_initialized && s.arc_target == value) return;
    s.arc_target = value;
    if (!s.arc_initialized || s.editing) {
        s.arc_initialized = true;
        s.arc_animating = false;
        lv_arc_set_value(s.arc, value);
        return;
    }
    /* 页面私有 timer 推进圆环，destroy 无需触碰旧树的动画或控件。 */
    s.arc_from = lv_arc_get_value(s.arc);
    s.arc_started = lv_tick_get();
    s.arc_animating = true;
}

static uint32_t selected_seconds(void)
{
    return lv_roller_get_selected(s.digits[0]) * 600U +
           lv_roller_get_selected(s.digits[1]) * 60U +
           lv_roller_get_selected(s.digits[2]) * 10U +
           lv_roller_get_selected(s.digits[3]);
}

static void duration_validity(lv_event_t *e)
{
    if (!s.surface || !s.editing || !s.save || !ui_menu_host_active()) return;
    if (e) {
        lv_obj_t *target = lv_event_get_target(e);
        if (target != s.digits[0] && target != s.digits[1] &&
            target != s.digits[2] && target != s.digits[3]) return;
    }
    bool valid = selected_seconds() > 0;
    if (valid) lv_obj_remove_state(s.save, LV_STATE_DISABLED);
    else lv_obj_add_state(s.save, LV_STATE_DISABLED);
    lv_label_set_text(s.hint, _(valid ? LV_I18N_POMODORO_SWIPE_DIGITS : LV_I18N_MENU_MIN_SECOND));
}

static void render(void)
{
    const svc_pomodoro_status_t *p = &s.state;
    uint32_t accent = p->phase == SVC_POMODORO_FOCUS ? FOCUS : BREAK;
    char text[64];
    lv_label_set_text(s.title, _(LV_I18N_MENU_POMODORO));
    lv_label_set_text(s.task, _(LV_I18N_POMODORO_TASK));
    snprintf(text, sizeof(text), "%02lu:%02lu", (unsigned long)p->remaining_seconds / 60,
             (unsigned long)p->remaining_seconds % 60);
    lv_label_set_text(s.timer, text);
    unsigned ordinal = p->focus_ordinal < 1 ? 1 : p->focus_ordinal > 4 ? 4 : p->focus_ordinal;
    snprintf(text, sizeof(text), _(LV_I18N_POMODORO_SESSION), ordinal);
    lv_label_set_text(s.ordinal, text);
    lv_label_set_text(s.status, _(p->phase == SVC_POMODORO_LONG_BREAK ? LV_I18N_POMODORO_LONG_BREAK :
        p->phase == SVC_POMODORO_BREAK ? LV_I18N_POMODORO_BREAK : p->running ?
        LV_I18N_POMODORO_FOCUSING : LV_I18N_POMODORO_READY));
    uint64_t percent = p->duration_seconds ?
        ((uint64_t)p->remaining_seconds * 100 + p->duration_seconds - 1) / p->duration_seconds : 0;
    progress(percent > 100 ? 100 : (int32_t)percent);
    for (unsigned i = 0; i < 4; ++i) {
        lv_obj_set_style_bg_color(s.dots[i], lv_color_hex(accent), 0);
        lv_obj_set_style_bg_opa(s.dots[i], i < ordinal ? LV_OPA_COVER : LV_OPA_30, 0);
    }
    lv_label_set_text(s.primary_label, _(p->running ? LV_I18N_POMODORO_PAUSE : LV_I18N_POMODORO_START));
    lv_obj_set_style_arc_color(s.arc, lv_color_hex(accent), LV_PART_INDICATOR);
    lv_obj_set_style_text_color(s.status, lv_color_hex(accent), 0);
    lv_obj_set_style_bg_color(s.primary, lv_color_hex(accent), 0);
    if (s.editing && s.panel) {
        lv_label_set_text(s.settings_title, _(LV_I18N_POMODORO_DURATION));
        lv_label_set_text(s.save_label, _(LV_I18N_MENU_CONFIRM));
        lv_label_set_text(s.cancel_label, _(LV_I18N_TRANSFER_CANCEL));
        for (unsigned i = 0; i < 4; ++i)
            lv_obj_set_style_bg_color(s.digits[i], lv_color_hex(accent), LV_PART_SELECTED);
        lv_obj_set_style_bg_color(s.save, lv_color_hex(accent), 0);
        duration_validity(NULL);
    }
}

static esp_err_t refresh(bool force)
{
    svc_pomodoro_status_t state;
    esp_err_t err = svc_pomodoro_status_get(&state);
    if (err != ESP_OK) return err;
    bool changed = !s.has_state || state.remaining_seconds != s.state.remaining_seconds ||
        state.duration_seconds != s.state.duration_seconds || state.running != s.state.running ||
        state.phase != s.state.phase || state.focus_ordinal != s.state.focus_ordinal;
    s.state = state;
    s.has_state = true;
    if (force || changed) render();
    return ESP_OK;
}

static void poll(lv_timer_t *timer)
{
    if (timer != s.poll || !s.surface || !ui_menu_host_active()) return;
    uint32_t now = lv_tick_get();
    if ((uint32_t)(now - s.last_poll) >= POLL_MS) {
        s.last_poll = now;
        refresh(false);
    }
    if (s.arc_animating) {
        uint32_t elapsed = lv_tick_elaps(s.arc_started);
        if (elapsed >= ARC_ANIM_MS) {
            lv_arc_set_value(s.arc, s.arc_target);
            s.arc_animating = false;
        } else {
            /* 立方 ease-out，定点计算避免引入浮点动画状态。 */
            int32_t t = (int32_t)(elapsed * 1024 / ARC_ANIM_MS);
            int32_t remain = 1024 - t;
            int32_t eased = 1024 - remain * remain * remain / (1024 * 1024);
            lv_arc_set_value(s.arc, s.arc_from + (s.arc_target - s.arc_from) * eased / 1024);
        }
    }
}

static void toggle(lv_event_t *e)
{
    if (!ui_menu_host_active() || !s.surface || s.editing ||
        lv_event_get_target(e) != s.primary || refresh(false) != ESP_OK) return;
    esp_err_t err = s.state.running ? svc_pomodoro_pause() : svc_pomodoro_start();
    if (err != ESP_OK) ESP_LOGW(TAG, "toggle failed: %s", esp_err_to_name(err));
    refresh(true);
}

static void reset(lv_event_t *e)
{
    if (!ui_menu_host_active() || !s.surface || s.editing || lv_event_get_target(e) != s.reset) return;
    esp_err_t err = svc_pomodoro_reset();
    if (err != ESP_OK) ESP_LOGW(TAG, "reset failed: %s", esp_err_to_name(err));
    refresh(true);
}

static void edit_duration(lv_event_t *e)
{
    if (!ui_menu_host_active() || !s.surface || s.editing || !s.has_state ||
        lv_event_get_target(e) != s.timer_hit) return;
    /* 同步暂停后再 push，编辑页可直接读取最终阶段，无异步序号竞态。 */
    esp_err_t err = svc_pomodoro_pause();
    if (err == ESP_OK) err = ui_menu_host_push(&duration_view);
    if (err != ESP_OK) ESP_LOGW(TAG, "open duration failed: %s", esp_err_to_name(err));
}

static void save_duration(lv_event_t *e)
{
    if (!ui_menu_host_active() || !s.surface || !s.editing ||
        lv_event_get_target(e) != s.save || selected_seconds() == 0) return;
    esp_err_t err = svc_pomodoro_duration_set(s.state.phase, selected_seconds());
    if (err == ESP_OK) ui_menu_host_pop();
    else ESP_LOGW(TAG, "duration save failed: %s", esp_err_to_name(err));
}

static void cancel(lv_event_t *e)
{
    if (ui_menu_host_active() && s.surface && s.editing && lv_event_get_target(e) == s.cancel)
        ui_menu_host_pop();
}

static void create_main(lv_obj_t *parent)
{
    s.surface = lv_obj_create(parent);
    plain(s.surface);
    lv_obj_set_size(s.surface, 466, 466);
    lv_obj_center(s.surface);
    lv_obj_set_style_radius(s.surface, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_clip_corner(s.surface, true, 0);
    lv_obj_set_style_bg_color(s.surface, lv_color_hex(BACKGROUND), 0);
    lv_obj_set_style_bg_opa(s.surface, LV_OPA_COVER, 0);
    s.title = label(s.surface, "", UI_FONT_ROLE_TITLE, 0xFFFFFF, 260, 17 + MAIN_OFFSET);
    s.status = label(s.surface, "", UI_FONT_ROLE_CAPTION, FOCUS, 240, 68 + MAIN_OFFSET);
    s.arc = lv_arc_create(s.surface);
    lv_obj_set_size(s.arc, 258, 258);
    lv_obj_align(s.arc, LV_ALIGN_TOP_MID, 0, 92 + MAIN_OFFSET);
    lv_obj_remove_flag(s.arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_style(s.arc, NULL, LV_PART_KNOB | LV_STATE_ANY);
    lv_arc_set_range(s.arc, 0, 100);
    lv_arc_set_rotation(s.arc, 270);
    lv_arc_set_bg_angles(s.arc, 0, 360);
    lv_arc_set_value(s.arc, 100);
    lv_obj_set_style_arc_width(s.arc, 16, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s.arc, 16, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s.arc, lv_color_hex(TRACK), LV_PART_MAIN);
    lv_obj_set_style_arc_color(s.arc, lv_color_hex(FOCUS), LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(s.arc, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(s.arc, true, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(s.arc, true, LV_PART_INDICATOR);
    s.timer = label(s.surface, "--:--", UI_FONT_ROLE_MENU_TITLE, 0xFFFFFF, 250, 168 + MAIN_OFFSET);
    s.timer_hit = lv_obj_create(s.surface);
    plain(s.timer_hit);
    lv_obj_set_size(s.timer_hit, 260, 74);
    lv_obj_align(s.timer_hit, LV_ALIGN_TOP_MID, 0, 158 + MAIN_OFFSET);
    lv_obj_set_style_bg_opa(s.timer_hit, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(s.timer_hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s.timer_hit, edit_duration, LV_EVENT_CLICKED, NULL);
    s.ordinal = label(s.surface, "", UI_FONT_ROLE_CAPTION, SECONDARY, 240, 242 + MAIN_OFFSET);
    s.task = label(s.surface, "", UI_FONT_ROLE_BODY, TASK, 250, 278 + MAIN_OFFSET);
    s.primary = button(s.surface, 158, 52, -34, 354 + MAIN_OFFSET, FOCUS, toggle);
    s.primary_label = label(s.primary, "", UI_FONT_ROLE_BODY, 0xFFFFFF, 144, 0);
    lv_obj_center(s.primary_label);
    s.reset = button(s.surface, 52, 52, 93, 354 + MAIN_OFFSET, CARD, reset);
    lv_obj_t *arc = lv_arc_create(s.reset);
    lv_obj_set_size(arc, 26, 26);
    lv_obj_center(arc);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB | LV_STATE_ANY);
    lv_arc_set_range(arc, 0, 100);
    lv_arc_set_rotation(arc, 45);
    lv_arc_set_value(arc, 76);
    lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, lv_color_hex(TASK), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);
    lv_obj_t *tip = lv_obj_create(s.reset);
    plain(tip);
    lv_obj_remove_flag(tip, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(tip, 6, 6);
    lv_obj_align(tip, LV_ALIGN_CENTER, 8, -8);
    lv_obj_set_style_radius(tip, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(tip, lv_color_hex(TASK), 0);
    for (unsigned i = 0; i < 4; ++i) {
        s.dots[i] = lv_obj_create(s.surface);
        plain(s.dots[i]);
        lv_obj_remove_flag(s.dots[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(s.dots[i], 9, 9);
        lv_obj_align(s.dots[i], LV_ALIGN_TOP_MID, (int32_t)i * 22 - 33, 428 + MAIN_OFFSET);
        lv_obj_set_style_radius(s.dots[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(s.dots[i], lv_color_hex(FOCUS), 0);
        lv_obj_set_style_bg_opa(s.dots[i], i == 0 ? LV_OPA_COVER : LV_OPA_30, 0);
    }
}

static void create_editor(void)
{
    lv_obj_t *overlay = lv_obj_create(s.surface);
    plain(overlay);
    lv_obj_set_size(overlay, 466, 466);
    lv_obj_center(overlay);
    lv_obj_set_style_radius(overlay, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_clip_corner(overlay, true, 0);
    lv_obj_set_style_bg_color(overlay, lv_color_hex(BACKGROUND), 0);
    lv_obj_set_style_bg_opa(overlay, LV_OPA_80, 0);
    s.panel = lv_obj_create(overlay);
    plain(s.panel);
    lv_obj_set_size(s.panel, 340, 300);
    lv_obj_center(s.panel);
    lv_obj_set_style_radius(s.panel, 32, 0);
    lv_obj_set_style_bg_color(s.panel, lv_color_hex(CARD), 0);
    lv_obj_set_style_bg_opa(s.panel, LV_OPA_COVER, 0);
    s.settings_title = label(s.panel, "", UI_FONT_ROLE_TITLE, 0xFFFFFF, 310, 18);
    s.colon = label(s.panel, ":", UI_FONT_ROLE_TITLE, 0xFFFFFF, 24, 110);
    s.hint = label(s.panel, "", UI_FONT_ROLE_CAPTION, SECONDARY, 310, 204);
    static const int32_t x[] = {-99, -37, 37, 99};
    for (unsigned i = 0; i < 4; ++i) {
        lv_obj_t *r = s.digits[i] = lv_roller_create(s.panel);
        ui_apply_font(r, UI_FONT_ROLE_BODY);
        lv_obj_set_style_text_font(r, ui_font_get(UI_FONT_ROLE_BODY)->font, LV_PART_SELECTED);
        lv_obj_set_style_text_line_space(r, 4, LV_PART_MAIN);
        lv_roller_set_options(r, i == 2 ? "0\n1\n2\n3\n4\n5" :
                             "0\n1\n2\n3\n4\n5\n6\n7\n8\n9", LV_ROLLER_MODE_INFINITE);
        lv_roller_set_visible_row_count(r, 3);
        lv_obj_set_width(r, 54);
        lv_obj_align(r, LV_ALIGN_TOP_MID, x[i], 70);
        lv_obj_set_style_border_width(r, 0, LV_PART_MAIN);
        lv_obj_set_style_radius(r, 16, LV_PART_MAIN);
        lv_obj_set_style_bg_color(r, lv_color_hex(BACKGROUND), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_text_color(r, lv_color_hex(SECONDARY), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_PART_SELECTED);
        lv_obj_set_style_text_color(r, lv_color_white(), LV_PART_SELECTED);
        lv_obj_set_style_anim_duration(r, 320, 0);
        lv_obj_add_flag(r, LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_SCROLL_ELASTIC);
        lv_obj_set_scroll_snap_y(r, LV_SCROLL_SNAP_CENTER);
        lv_obj_add_event_cb(r, duration_validity, LV_EVENT_VALUE_CHANGED, NULL);
        lv_obj_add_event_cb(r, duration_validity, LV_EVENT_RELEASED, NULL);
        lv_obj_add_event_cb(r, duration_validity, LV_EVENT_PRESS_LOST, NULL);
    }
    s.cancel = button(s.panel, 136, 48, -73, 234, TRACK, cancel);
    s.cancel_label = label(s.cancel, "", UI_FONT_ROLE_BODY, 0xFFFFFF, 128, 0);
    lv_obj_center(s.cancel_label);
    s.save = button(s.panel, 136, 48, 73, 234, FOCUS, save_duration);
    s.save_label = label(s.save, "", UI_FONT_ROLE_BODY, 0xFFFFFF, 128, 0);
    lv_obj_center(s.save_label);
}

static esp_err_t build(lv_obj_t *parent)
{
    memset(&s, 0, sizeof(s));
    create_main(parent);
    esp_err_t err = refresh(true);
    if (err != ESP_OK) return err;
    s.last_poll = lv_tick_get();
    s.poll = lv_timer_create(poll, FRAME_MS, NULL);
    return s.poll ? ESP_OK : ESP_ERR_NO_MEM;
}

static esp_err_t duration_build(lv_obj_t *parent)
{
    memset(&s, 0, sizeof(s));
    s.editing = true;
    esp_err_t err = svc_pomodoro_status_get(&s.state);
    if (err != ESP_OK) return err;
    s.has_state = true;
    create_main(parent);
    create_editor();
    uint32_t seconds = s.state.duration_seconds;
    if (seconds > 5999U) seconds = 5999U;
    unsigned digits[] = {seconds / 600, seconds / 60 % 10, seconds % 60 / 10, seconds % 10};
    for (unsigned i = 0; i < 4; ++i) lv_roller_set_selected(s.digits[i], digits[i], LV_ANIM_OFF);
    render();
    return ESP_OK;
}

static void destroy(void)
{
    if (s.poll) lv_timer_delete(s.poll);
    /* 只释放页面引用；控件及滚轮内部动画由 Host/LVGL 管理。 */
    memset(&s, 0, sizeof(s));
}

static void notify(int id, const void *data)
{
    (void)data;
    if (id != UI_NOTIFY_LANG_CHANGED || !s.surface) return;
    font(s.title, UI_FONT_ROLE_TITLE); font(s.status, UI_FONT_ROLE_CAPTION);
    font(s.timer, UI_FONT_ROLE_MENU_TITLE); font(s.ordinal, UI_FONT_ROLE_CAPTION);
    font(s.task, UI_FONT_ROLE_BODY); font(s.primary_label, UI_FONT_ROLE_BODY);
    if (s.editing) {
        font(s.settings_title, UI_FONT_ROLE_TITLE); font(s.colon, UI_FONT_ROLE_TITLE);
        font(s.hint, UI_FONT_ROLE_CAPTION);
        font(s.save_label, UI_FONT_ROLE_BODY); font(s.cancel_label, UI_FONT_ROLE_BODY);
        for (unsigned i = 0; i < 4; ++i) {
            ui_apply_font(s.digits[i], UI_FONT_ROLE_BODY);
            lv_obj_set_style_text_font(s.digits[i], ui_font_get(UI_FONT_ROLE_BODY)->font, LV_PART_SELECTED);
            lv_obj_set_style_text_line_space(s.digits[i], 4, LV_PART_MAIN);
            lv_roller_set_visible_row_count(s.digits[i], 3);
        }
    }
    render();
}

const ui_menu_view_t ui_menu_pomodoro_view = {.build = build, .destroy = destroy, .notify = notify};
static const ui_menu_view_t duration_view = {.build = duration_build, .destroy = destroy, .notify = notify};
