#include "ui_menu_pomodoro.h"
#include "app_bridge.h"
#include "lv_i18n.h"
#include "ui_helpers.h"
#include "ui_notify.h"
#include <stdio.h>
#include <string.h>

/* Native monochrome geometry; MenuHost owns the handle and navigation. */
enum {
    BACKGROUND = 0x000000, TRACK = 0x303030, CARD = 0x222222,
    FOCUS = 0xFFFFFF, SECONDARY = 0x9A9A9A,
};

static struct {
    lv_obj_t *surface, *title, *status, *arc, *timer, *timer_hit;
    lv_obj_t *ordinal, *primary, *primary_label, *reset;
    lv_obj_t *panel, *settings_title, *hint, *digits[4], *save, *save_label;
    lv_obj_t *cancel, *cancel_label, *colon;
    app_ui_msg_t state;
    bool has_state, editing, ready, arc_initialized;
    uint8_t edit_phase;
    uint32_t min_sequence;
    int32_t arc_target;
} s;

/* Host destroys the previous View before building its child. Carry only a
   visual snapshot across that synchronous transition, never editable state. */
static app_ui_msg_t s_editor_seed;
static bool s_seed_pending;
static const ui_menu_view_t duration_view;

static void set_text(lv_obj_t *obj, const char *text)
{
    if (strcmp(lv_label_get_text(obj), text) != 0) lv_label_set_text(obj, text);
}

static void plain(lv_obj_t *obj)
{
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, ui_font_role_t role,
                       uint32_t color, int32_t width, int32_t y)
{
    lv_obj_t *obj = ui_label(parent, text);
    lv_obj_set_width(obj, width);
    ui_apply_font(obj, role);
    lv_label_set_long_mode(obj, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(obj, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(obj, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

static void style_button(lv_obj_t *obj, int32_t width, int32_t height,
                        int32_t x, int32_t y, uint32_t color,
                        bool icon)
{
    plain(obj);
    lv_obj_set_size(obj, width, height);
    lv_obj_align(obj, LV_ALIGN_TOP_MID, x, y);
    lv_obj_set_style_radius(obj, height / 2, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_30, LV_STATE_DISABLED);
    lv_obj_set_style_bg_color(obj, lv_color_hex(color == FOCUS ? 0xCCCCCC : 0x555555),
                              LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    if (!icon) {
        lv_obj_t *caption = lv_obj_get_child(obj, 0);
        lv_obj_set_width(caption, width - 12);
        lv_label_set_long_mode(caption, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(caption, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(caption,
            color == FOCUS ? lv_color_black() : lv_color_white(), 0);
        lv_obj_center(caption);
    }
}

static esp_err_t send(app_ui_command_type_t type)
{
    app_ui_command_t c = APP_UI_COMMAND_INITIALIZER(APP_ID_POMODORO, type);
    c.payload.open_app.app_id = APP_ID_POMODORO;
    return app_ui_command_post(&c);
}

static void arc_value(void *obj, int32_t value) { lv_arc_set_value(obj, value); }

static void progress(int32_t value)
{
    if (s.arc_initialized && s.arc_target == value) {
        if (!s.state.payload.pomodoro.running && lv_anim_get(s.arc, arc_value)) {
            lv_anim_delete(s.arc, arc_value);
            lv_arc_set_value(s.arc, value);
        }
        return;
    }
    s.arc_target = value;
    lv_anim_delete(s.arc, arc_value);
    if (!s.arc_initialized || !s.state.payload.pomodoro.running) {
        s.arc_initialized = true;
        lv_arc_set_value(s.arc, value);
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s.arc);
    lv_anim_set_exec_cb(&a, arc_value);
    lv_anim_set_values(&a, lv_arc_get_value(s.arc), value);
    lv_anim_set_duration(&a, 180);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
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
    (void)e;
    if (!s.surface || !s.editing || !s.save) return;
    bool valid = s.ready && selected_seconds() > 0;
    if (valid) lv_obj_remove_state(s.save, LV_STATE_DISABLED);
    else lv_obj_add_state(s.save, LV_STATE_DISABLED);
    set_text(s.hint, lv_i18n_get(!s.ready ? LV_I18N_APPS_LOADING :
        valid ? LV_I18N_APPS_POMODORO_SWIPE_DIGITS : LV_I18N_APPS_MIN_SECOND));
}

static void render(void)
{
    if (!s.surface) return;
    if (s.editing) {
        set_text(s.settings_title, lv_i18n_get(LV_I18N_APPS_POMODORO_SET_DURATION));
        set_text(s.save_label, lv_i18n_get(LV_I18N_APPS_POMODORO_CONFIRM));
        set_text(s.cancel_label, lv_i18n_get(LV_I18N_TRANSFER_CANCEL));
        duration_validity(NULL);
        return;
    }
    set_text(s.title, lv_i18n_get(LV_I18N_MENU_POMODORO));
    const app_ui_pomodoro_state_t *p = &s.state.payload.pomodoro;
    if (s.has_state) {
        char text[64];
        snprintf(text, sizeof(text), "%02lu:%02lu", (unsigned long)p->remaining_seconds / 60,
                 (unsigned long)p->remaining_seconds % 60);
        set_text(s.timer, text);
        unsigned ordinal = p->focus_ordinal < 1 ? 1 : p->focus_ordinal > 4 ? 4 : p->focus_ordinal;
        snprintf(text, sizeof(text), lv_i18n_get(LV_I18N_APPS_POMODORO_SESSION), ordinal);
        set_text(s.ordinal, text);
        set_text(s.status, lv_i18n_get(p->phase == 2 ? LV_I18N_APPS_LONG_BREAK :
            p->phase == 1 ? LV_I18N_APPS_BREAK : p->running ?
            LV_I18N_APPS_POMODORO_FOCUSING : LV_I18N_APPS_POMODORO_READY));
        uint64_t percent = p->duration_seconds ?
            ((uint64_t)p->remaining_seconds * 100 + p->duration_seconds - 1) / p->duration_seconds : 0;
        progress(percent > 100 ? 100 : (int32_t)percent);
    } else {
        set_text(s.status, lv_i18n_get(LV_I18N_APPS_LOADING));
        set_text(s.timer, "--:--");
        set_text(s.ordinal, "");
    }
    set_text(s.primary_label, lv_i18n_get(p->running ? LV_I18N_APPS_PAUSE : LV_I18N_APPS_START));
}

void ui_menu_pomodoro_state(const app_ui_msg_t *m)
{
    if (!s.surface || !m || m->version != APP_UI_MSG_VERSION ||
        m->size != sizeof(*m) || m->app_id != APP_ID_POMODORO ||
        m->type != APP_UI_STATE_POMODORO) return;
    /* Serial arithmetic accepts UINT32_MAX -> 0 while rejecting queued ticks
       older than PAUSE. Only a paused reply may choose the edited phase. */
    if (s.editing && !s.ready &&
        ((int32_t)(m->sequence - s.min_sequence) < 0 || m->payload.pomodoro.running)) return;
    s.state = *m;
    s.has_state = true;
    if (s.editing && !s.ready) {
        uint32_t seconds = m->payload.pomodoro.duration_seconds;
        if (seconds > 5999U) seconds = 5999U;
        s.edit_phase = m->payload.pomodoro.phase;
        unsigned digits[] = {seconds / 600, seconds / 60 % 10, seconds % 60 / 10, seconds % 10};
        for (unsigned i = 0; i < 4; ++i) {
            lv_roller_set_selected(s.digits[i], digits[i], LV_ANIM_OFF);
            lv_obj_remove_state(s.digits[i], LV_STATE_DISABLED);
        }
        s.ready = true;
    }
    render();
}

static void toggle(lv_event_t *e)
{
    if (ui_menu_host_active() && s.surface && !s.editing &&
        lv_event_get_target(e) == s.primary && s.has_state)
        send(s.state.payload.pomodoro.running ? APP_UI_CMD_POMODORO_PAUSE : APP_UI_CMD_POMODORO_START);
}

static void reset(lv_event_t *e)
{
    if (ui_menu_host_active() && s.surface && !s.editing && lv_event_get_target(e) == s.reset)
        send(APP_UI_CMD_POMODORO_RESET);
}

static void edit_duration(lv_event_t *e)
{
    if (!ui_menu_host_active() || !s.surface || s.editing || !s.has_state ||
        lv_event_get_target(e) != s.timer_hit) return;
    uint32_t min_sequence = s.state.sequence + 1U;
    if (send(APP_UI_CMD_POMODORO_PAUSE) != ESP_OK) return;
    s_editor_seed = s.state;
    s_seed_pending = true;
    if (ui_menu_host_push(&duration_view) == ESP_OK) s.min_sequence = min_sequence;
    s_seed_pending = false;
}

static void save_duration(lv_event_t *e)
{
    if (!ui_menu_host_active() || !s.surface || !s.editing || !s.ready ||
        lv_event_get_target(e) != s.save || selected_seconds() == 0) return;
    app_ui_command_t c = APP_UI_COMMAND_INITIALIZER(APP_ID_POMODORO, APP_UI_CMD_POMODORO_SET_DURATION);
    c.payload.pomodoro_duration.phase = s.edit_phase;
    c.payload.pomodoro_duration.seconds = selected_seconds();
    if (app_ui_command_post(&c) == ESP_OK) ui_menu_host_pop();
}

static void cancel(lv_event_t *e)
{
    if (ui_menu_host_active() && s.surface && s.editing && lv_event_get_target(e) == s.cancel)
        ui_menu_host_pop();
}

static void create_surface(lv_obj_t *parent)
{
    s.surface = lv_obj_create(parent);
    plain(s.surface);
    ui_style_screen(s.surface);
    lv_obj_set_size(s.surface, 466, 466);
    lv_obj_center(s.surface);
    lv_obj_set_style_radius(s.surface, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_clip_corner(s.surface, true, 0);
    lv_obj_set_style_bg_color(s.surface, lv_color_hex(BACKGROUND), 0);
    lv_obj_set_style_bg_opa(s.surface, LV_OPA_COVER, 0);
}

static void create_main(lv_obj_t *parent)
{
    create_surface(parent);
    s.title = label(s.surface, "", UI_FONT_ROLE_TITLE, 0xFFFFFF, 346, 60);
    ui_i18n_tag(s.title, LV_I18N_MENU_POMODORO, UI_FONT_ROLE_TITLE);
    s.status = label(s.surface, "", UI_FONT_ROLE_CAPTION, SECONDARY, 306, 111);
    s.arc = lv_arc_create(s.surface);
    lv_obj_set_size(s.arc, 232, 232);
    lv_obj_align(s.arc, LV_ALIGN_TOP_MID, 0, 143);
    lv_obj_remove_flag(s.arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_style(s.arc, NULL, LV_PART_KNOB | LV_STATE_ANY);
    lv_arc_set_range(s.arc, 0, 100);
    lv_arc_set_rotation(s.arc, 270);
    lv_arc_set_bg_angles(s.arc, 0, 360);
    lv_arc_set_value(s.arc, 100);
    lv_obj_set_style_arc_width(s.arc, 14, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s.arc, 14, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s.arc, lv_color_hex(TRACK), LV_PART_MAIN);
    lv_obj_set_style_arc_color(s.arc, lv_color_hex(FOCUS), LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(s.arc, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(s.arc, false, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(s.arc, false, LV_PART_INDICATOR);
    lv_obj_t *dial = lv_obj_create(s.surface);
    lv_obj_remove_style_all(dial);
    lv_obj_remove_flag(dial, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(dial, 188, 188);
    lv_obj_align(dial, LV_ALIGN_TOP_MID, 0, 165);
    lv_obj_set_style_radius(dial, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dial, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(dial, LV_OPA_COVER, 0);
    s.timer = label(s.surface, "--:--", UI_FONT_ROLE_MENU_TITLE, 0x000000, 246, 219);
    s.timer_hit = lv_obj_create(s.surface);
    plain(s.timer_hit);
    lv_obj_set_size(s.timer_hit, 188, 110);
    lv_obj_align(s.timer_hit, LV_ALIGN_TOP_MID, 0, 195);
    lv_obj_set_style_bg_opa(s.timer_hit, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(s.timer_hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s.timer_hit, edit_duration, LV_EVENT_CLICKED, NULL);
    s.ordinal = label(s.surface, "", UI_FONT_ROLE_CAPTION, 0x444444, 188, 280);
    s.primary = ui_button(s.surface, LV_I18N_APPS_START, toggle, NULL);
    style_button(s.primary, 152, 56, -38, 383, FOCUS, false);
    s.primary_label = lv_obj_get_child(s.primary, 0);
    s.reset = lv_button_create(s.surface);
    style_button(s.reset, 56, 56, 82, 383, TRACK, true);
    lv_obj_add_event_cb(s.reset, reset, LV_EVENT_CLICKED, NULL);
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
    lv_obj_set_style_arc_color(arc, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);
    static const lv_point_precise_t arrow[] = {{0, 0}, {0, 7}, {7, 7}};
    lv_obj_t *tip = lv_line_create(s.reset);
    lv_line_set_points(tip, arrow, 3);
    lv_obj_align(tip, LV_ALIGN_CENTER, -9, -5);
    lv_obj_set_style_line_width(tip, 3, 0);
    lv_obj_set_style_line_color(tip, lv_color_white(), 0);
    lv_obj_set_style_line_rounded(tip, true, 0);
}

static void align_editor_colon(void)
{
    lv_obj_update_layout(s.panel);
    lv_obj_align(s.colon, LV_ALIGN_TOP_MID, 0, lv_obj_get_y(s.digits[0]) +
        (lv_obj_get_height(s.digits[0]) - lv_obj_get_height(s.colon)) / 2);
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
    lv_obj_set_style_bg_opa(overlay, LV_OPA_COVER, 0);
    s.panel = lv_obj_create(overlay);
    plain(s.panel);
    lv_obj_set_size(s.panel, 340, 370);
    lv_obj_align(s.panel, LV_ALIGN_TOP_MID, 0, 50);
    lv_obj_set_style_radius(s.panel, 0, 0);
    lv_obj_set_style_bg_color(s.panel, lv_color_hex(BACKGROUND), 0);
    lv_obj_set_style_bg_opa(s.panel, LV_OPA_COVER, 0);
    s.settings_title = label(s.panel, "", UI_FONT_ROLE_TITLE, 0xFFFFFF, 330, 10);
    ui_i18n_tag(s.settings_title, LV_I18N_APPS_POMODORO_SET_DURATION, UI_FONT_ROLE_TITLE);
    s.colon = label(s.panel, ":", UI_FONT_ROLE_TITLE, 0xFFFFFF, 24, 152);
    s.hint = label(s.panel, "", UI_FONT_ROLE_CAPTION, SECONDARY, 310, 256);
    const ui_font_variant_t *roller_font = ui_font_get(UI_FONT_ROLE_BODY);
    static const int32_t x[] = {-99, -37, 37, 99};
    for (unsigned i = 0; i < 4; ++i) {
        lv_obj_t *r = s.digits[i] = lv_roller_create(s.panel);
        lv_obj_set_style_text_font(r, roller_font->font, LV_PART_MAIN);
        lv_obj_set_style_text_font(r, roller_font->font, LV_PART_SELECTED);
        lv_obj_set_style_text_line_space(r, roller_font->line_space, LV_PART_MAIN);
        lv_obj_set_style_text_line_space(r, roller_font->line_space, LV_PART_SELECTED);
        lv_roller_set_options(r, i == 2 ? "0\n1\n2\n3\n4\n5" :
                             "0\n1\n2\n3\n4\n5\n6\n7\n8\n9", LV_ROLLER_MODE_INFINITE);
        lv_roller_set_visible_row_count(r, 3);
        lv_obj_set_width(r, 54);
        lv_obj_align(r, LV_ALIGN_TOP_MID, x[i], 111);
        lv_obj_set_style_border_width(r, 0, LV_PART_MAIN);
        lv_obj_set_style_radius(r, 16, LV_PART_MAIN);
        lv_obj_set_style_bg_color(r, lv_color_hex(BACKGROUND), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_text_color(r, lv_color_hex(SECONDARY), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_PART_SELECTED);
        lv_obj_set_style_bg_color(r, lv_color_white(), LV_PART_SELECTED);
        lv_obj_set_style_text_color(r, lv_color_black(), LV_PART_SELECTED);
        lv_obj_set_style_anim_duration(r, 180, 0);
        lv_obj_add_flag(r, LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_SCROLL_ELASTIC);
        lv_obj_set_scroll_snap_y(r, LV_SCROLL_SNAP_CENTER);
        lv_obj_add_state(r, LV_STATE_DISABLED);
        lv_obj_add_event_cb(r, duration_validity, LV_EVENT_VALUE_CHANGED, NULL);
        lv_obj_add_event_cb(r, duration_validity, LV_EVENT_RELEASED, NULL);
        lv_obj_add_event_cb(r, duration_validity, LV_EVENT_PRESS_LOST, NULL);
    }
    s.cancel = ui_button(s.panel, LV_I18N_TRANSFER_CANCEL, cancel, NULL);
    style_button(s.cancel, 136, 56, -74, 314, TRACK, false);
    s.cancel_label = lv_obj_get_child(s.cancel, 0);
    s.save = ui_button(s.panel, LV_I18N_APPS_POMODORO_CONFIRM, save_duration, NULL);
    style_button(s.save, 136, 56, 74, 314, FOCUS, false);
    s.save_label = lv_obj_get_child(s.save, 0);
    lv_obj_add_state(s.save, LV_STATE_DISABLED);
    align_editor_colon();
}

static esp_err_t build(lv_obj_t *parent)
{
    memset(&s, 0, sizeof(s));
    create_main(parent);
    render();
    send(APP_UI_CMD_OPEN_APP);
    send(APP_UI_CMD_REQUEST_STATE);
    return ESP_OK;
}

static esp_err_t duration_build(lv_obj_t *parent)
{
    memset(&s, 0, sizeof(s));
    s.editing = true;
    if (s_seed_pending) {
        s.state = s_editor_seed;
        s.has_state = true;
        s.edit_phase = s.state.payload.pomodoro.phase;
        s.min_sequence = s.state.sequence + 1U;
    }
    s_seed_pending = false;
    create_surface(parent);
    create_editor();
    render();
    send(APP_UI_CMD_OPEN_APP);
    send(APP_UI_CMD_REQUEST_STATE);
    return ESP_OK;
}

static void stop_animations(lv_obj_t *obj)
{
    lv_anim_delete(obj, NULL);
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i)
        stop_animations(lv_obj_get_child(obj, i));
}

static void destroy(void)
{
    if (s.surface) {
        stop_animations(s.surface);
        send(APP_UI_CMD_CLOSE_APP);
    }
    /* Host owns the widgets, including during an outgoing screen animation. */
    memset(&s, 0, sizeof(s));
}

static void notify(int id, const void *data)
{
    (void)data;
    if (id != UI_NOTIFY_LANG_CHANGED || !s.surface) return;
    ui_retranslate(s.surface);
    if (!s.editing) {
        ui_apply_font(s.status, UI_FONT_ROLE_CAPTION);
        ui_apply_font(s.timer, UI_FONT_ROLE_MENU_TITLE);
        ui_apply_font(s.ordinal, UI_FONT_ROLE_CAPTION);
        ui_apply_font(s.primary_label, UI_FONT_ROLE_BODY);
    }
    if (s.editing) {
        ui_apply_font(s.colon, UI_FONT_ROLE_TITLE);
        ui_apply_font(s.hint, UI_FONT_ROLE_CAPTION);
        const ui_font_variant_t *roller_font = ui_font_get(UI_FONT_ROLE_BODY);
        for (unsigned i = 0; i < 4; ++i) {
            lv_obj_set_style_text_font(s.digits[i], roller_font->font, LV_PART_MAIN);
            lv_obj_set_style_text_font(s.digits[i], roller_font->font, LV_PART_SELECTED);
            lv_obj_set_style_text_line_space(s.digits[i], roller_font->line_space, LV_PART_MAIN);
            lv_obj_set_style_text_line_space(s.digits[i], roller_font->line_space, LV_PART_SELECTED);
            lv_roller_set_visible_row_count(s.digits[i], 3);
        }
        align_editor_colon();
    }
    render();
}

const ui_menu_view_t ui_menu_pomodoro_view = {.build = build, .destroy = destroy, .notify = notify};
static const ui_menu_view_t duration_view = {.build = duration_build, .destroy = destroy, .notify = notify};
