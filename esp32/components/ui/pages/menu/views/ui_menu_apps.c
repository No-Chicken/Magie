#include "ui_menu_apps.h"
#include "app_bridge.h"
#include "ui_notify.h"
#include <stdio.h>
#include <string.h>

static lv_obj_t *s_text;
static app_id_t s_app;
static app_ui_msg_t s_state;
static bool s_has_state;
static bool s_edit_duration, s_edit_ready;
static uint8_t s_edit_phase;
static uint32_t s_edit_min_sequence;
static lv_obj_t *s_digits[4], *s_save;
static const ui_menu_view_t duration_view;

static lv_i18n_key_t phase_key(uint8_t phase)
{
    return phase == 0 ? LV_I18N_APPS_FOCUS :
           phase == 2 ? LV_I18N_APPS_LONG_BREAK : LV_I18N_APPS_BREAK;
}

static uint32_t selected_seconds(void)
{
    return lv_roller_get_selected(s_digits[0]) * 600U +
           lv_roller_get_selected(s_digits[1]) * 60U +
           lv_roller_get_selected(s_digits[2]) * 10U +
           lv_roller_get_selected(s_digits[3]);
}

static void duration_validity(lv_event_t *e)
{
    (void)e;
    if (!s_save || !s_edit_ready) return;
    bool valid = selected_seconds() > 0;
    if (valid) lv_obj_remove_state(s_save, LV_STATE_DISABLED);
    else lv_obj_add_state(s_save, LV_STATE_DISABLED);
    char text[128];
    snprintf(text, sizeof(text), "%s\n%s", lv_i18n_get(phase_key(s_edit_phase)),
             lv_i18n_get(valid ? LV_I18N_APPS_DURATION_HINT : LV_I18N_APPS_MIN_SECOND));
    lv_label_set_text(s_text, text);
}

static esp_err_t send(app_ui_command_type_t type)
{
    app_ui_command_t c = APP_UI_COMMAND_INITIALIZER(s_app, type);
    c.payload.open_app.app_id = s_app;
    return app_ui_command_post(&c);
}

static void render(void)
{
    if (!s_text) {
        return;
    }
    ui_apply_font(s_text, UI_FONT_ROLE_BODY);
    if (!s_has_state) {
        lv_label_set_text(s_text, lv_i18n_get(LV_I18N_APPS_LOADING));
        return;
    }
    char text[256];
    if (s_edit_duration) {
        if (!s_edit_ready) {
            uint32_t seconds = s_state.payload.pomodoro.duration_seconds;
            if (seconds > 5999U) seconds = 5999U;
            s_edit_phase = s_state.payload.pomodoro.phase;
            unsigned digits[] = {seconds / 600, seconds / 60 % 10,
                                 seconds % 60 / 10, seconds % 10};
            for (unsigned i = 0; i < 4; ++i)
                lv_roller_set_selected(s_digits[i], digits[i], LV_ANIM_OFF);
            s_edit_ready = true;
        }
        duration_validity(NULL);
        return;
    }
    if (s_app == APP_ID_WEATHER) {
        const app_ui_weather_state_t *w = &s_state.payload.weather;
        if (w->status == APP_UI_WEATHER_STATUS_ERROR) {
            lv_label_set_text(s_text, lv_i18n_get(LV_I18N_APPS_UNAVAILABLE));
            return;
        }
        snprintf(text, sizeof(text), "%s\n%.23s  %d C\n%.47s\n%.31s\n%s %u%%",
                 lv_i18n_get(LV_I18N_APPS_DEMO), w->name, w->temperature_c,
                 w->description, w->metric, lv_i18n_get(LV_I18N_APPS_HUMIDITY),
                 w->humidity_percent);
    } else if (s_app == APP_ID_POMODORO) {
        const app_ui_pomodoro_state_t *p = &s_state.payload.pomodoro;
        snprintf(text, sizeof(text), "%s %u/4  %lu:%02lu\n%s",
                 lv_i18n_get(phase_key(p->phase)), p->focus_ordinal,
                 (unsigned long)p->remaining_seconds / 60,
                 (unsigned long)p->remaining_seconds % 60,
                 lv_i18n_get(p->running ? LV_I18N_APPS_RUNNING
                                        : LV_I18N_APPS_PAUSED));
    } else {
        const app_ui_codex_usage_state_t *c = &s_state.payload.codex_usage;
        const char *status = lv_i18n_get(c->status == 0 ? LV_I18N_APPS_READY :
                                        c->status == 1 ? LV_I18N_APPS_PARTIAL :
                                        c->status == 2 ? LV_I18N_APPS_LOGIN_REQUIRED :
                                                         LV_I18N_APPS_UNAVAILABLE);
        if (c->page == 0) {
            snprintf(text, sizeof(text), "%s · %.31s\n%s %lu%%\n%s %lu%%\n%s",
                     lv_i18n_get(LV_I18N_APPS_DEMO), c->plan,
                     lv_i18n_get(LV_I18N_APPS_SESSION),
                     (unsigned long)c->session_percent,
                     lv_i18n_get(LV_I18N_APPS_WEEK),
                     (unsigned long)c->weekly_percent, status);
        } else {
            char tokens[sizeof(c->token_text) + 1];
            memcpy(tokens, c->token_text, sizeof(c->token_text));
            tokens[sizeof(c->token_text)] = '\0';
            snprintf(text, sizeof(text), "%s\n%s: %s\n%s",
                     lv_i18n_get(LV_I18N_APPS_DEMO),
                     lv_i18n_get(LV_I18N_APPS_TOKENS),
                     c->has_today ? tokens : lv_i18n_get(LV_I18N_APPS_NO_DATA), status);
        }
    }
    lv_label_set_text(s_text, text);
}

void ui_menu_apps_state(const app_ui_msg_t *m)
{
    if (!s_text || !m || m->version != APP_UI_MSG_VERSION ||
        m->size != sizeof(*m) || m->app_id != s_app) {
        return;
    }
    if ((s_app == APP_ID_WEATHER && m->type != APP_UI_STATE_WEATHER) ||
        (s_app == APP_ID_POMODORO && m->type != APP_UI_STATE_POMODORO) ||
        (s_app == APP_ID_CODEX_USAGE && m->type != APP_UI_STATE_CODEX_USAGE)) {
        return;
    }
    /* The FIFO can still contain ticks emitted before PAUSE. Do not let
       those initialize the editor or select a phase that just completed. */
    if (s_edit_duration && !s_edit_ready &&
        ((int32_t)(m->sequence - s_edit_min_sequence) < 0 ||
         m->payload.pomodoro.running)) return;
    s_state = *m;
    s_has_state = true;
    render();
}

static void action(lv_event_t *e)
{
    if (ui_menu_host_active()) {
        send((app_ui_command_type_t)(uintptr_t)lv_event_get_user_data(e));
    }
}

static void duration(lv_event_t *e)
{
    if (!ui_menu_host_active()) {
        return;
    }
    unsigned minutes = (unsigned)(uintptr_t)lv_event_get_user_data(e);
    app_ui_command_t c = APP_UI_COMMAND_INITIALIZER(
        APP_ID_POMODORO, APP_UI_CMD_POMODORO_SET_DURATION);
    c.payload.pomodoro_duration.phase =
        s_has_state ? s_state.payload.pomodoro.phase : 0;
    c.payload.pomodoro_duration.seconds = minutes * 60;
    (void)app_ui_command_post(&c);
}

static void edit_duration(lv_event_t *e)
{
    (void)e;
    if (!ui_menu_host_active() || !s_has_state) return;
    uint32_t min_sequence = s_state.sequence + 1U;
    if (send(APP_UI_CMD_POMODORO_PAUSE) != ESP_OK) return;
    if (ui_menu_host_push(&duration_view) == ESP_OK)
        s_edit_min_sequence = min_sequence;
}

static void save_duration(lv_event_t *e)
{
    (void)e;
    if (!ui_menu_host_active() || !s_edit_ready || selected_seconds() == 0) return;
    app_ui_command_t c = APP_UI_COMMAND_INITIALIZER(
        APP_ID_POMODORO, APP_UI_CMD_POMODORO_SET_DURATION);
    c.payload.pomodoro_duration.phase = s_edit_phase;
    c.payload.pomodoro_duration.seconds = selected_seconds();
    if (app_ui_command_post(&c) == ESP_OK) ui_menu_host_pop();
}

static void back(lv_event_t *e)
{
    (void)e;
    if (ui_menu_host_active()) {
        ui_menu_host_pop();
    }
}

static void button(lv_obj_t *p, lv_i18n_key_t key, int x, int y,
                   lv_event_cb_t cb, uintptr_t data)
{
    lv_obj_t *b = ui_button(p, key, cb, (void *)data);
    lv_obj_set_size(b, 120, 48);
    lv_obj_align(b, LV_ALIGN_TOP_MID, x, y);
}

static esp_err_t build(lv_obj_t *p, app_id_t id, lv_i18n_key_t key)
{
    s_app = id;
    s_state = (app_ui_msg_t){0};
    s_has_state = false;
    s_edit_duration = false;
    lv_obj_t *t = ui_title(p, key);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 76);
    s_text = ui_label(p, "");
    lv_obj_set_width(s_text, 360);
    lv_obj_set_style_text_align(s_text, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_text, LV_ALIGN_TOP_MID, 0, 138);
    if (id == APP_ID_POMODORO) {
        button(p, LV_I18N_APPS_START, -126, 260, action,
               APP_UI_CMD_POMODORO_START);
        button(p, LV_I18N_APPS_PAUSE, 0, 260, action,
               APP_UI_CMD_POMODORO_PAUSE);
        button(p, LV_I18N_APPS_RESET, 126, 260, action,
               APP_UI_CMD_POMODORO_RESET);
        button(p, LV_I18N_APPS_5_MIN, -126, 318, duration, 5);
        button(p, LV_I18N_APPS_25_MIN, 0, 318, duration, 25);
        button(p, LV_I18N_APPS_50_MIN, 126, 318, duration, 50);
        button(p, LV_I18N_SETTINGS, 0, 204, edit_duration, 0);
    } else if (id == APP_ID_CODEX_USAGE) {
        button(p, LV_I18N_APPS_PREV, -126, 302, action,
               APP_UI_CMD_CODEX_USAGE_PREVIOUS_PAGE);
        button(p, LV_I18N_APPS_REFRESH, 0, 302, action,
               APP_UI_CMD_CODEX_USAGE_REFRESH);
        button(p, LV_I18N_APPS_NEXT, 126, 302, action,
               APP_UI_CMD_CODEX_USAGE_NEXT_PAGE);
    }
    button(p, LV_I18N_BACK, 0, 380, back, 0);
    render();
    send(APP_UI_CMD_OPEN_APP);
    send(APP_UI_CMD_REQUEST_STATE);
    return ESP_OK;
}

static void destroy(void)
{
    if (s_text) {
        send(APP_UI_CMD_HOLD_CANCEL);
        send(APP_UI_CMD_CLOSE_APP);
    }
    s_text = NULL;
    s_has_state = false;
    s_edit_duration = s_edit_ready = false;
    s_save = NULL;
    memset(s_digits, 0, sizeof(s_digits));
    memset(&s_state, 0, sizeof(s_state));
}

static esp_err_t duration_build(lv_obj_t *p)
{
    s_app = APP_ID_POMODORO;
    s_state = (app_ui_msg_t){0};
    s_has_state = s_edit_ready = false;
    s_edit_duration = true;
    lv_obj_t *t = ui_title(p, LV_I18N_SETTINGS);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 76);
    s_text = ui_label(p, "");
    lv_obj_set_width(s_text, 340);
    lv_obj_set_style_text_align(s_text, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_text, LV_ALIGN_TOP_MID, 0, 138);
    for (unsigned i = 0; i < 4; ++i) {
        s_digits[i] = lv_roller_create(p);
        lv_roller_set_options(s_digits[i], i == 2 ? "0\n1\n2\n3\n4\n5" :
                              "0\n1\n2\n3\n4\n5\n6\n7\n8\n9", LV_ROLLER_MODE_NORMAL);
        lv_obj_set_width(s_digits[i], 52);
        lv_roller_set_visible_row_count(s_digits[i], 3);
        lv_obj_align(s_digits[i], LV_ALIGN_TOP_MID, (int)i * 58 - 93 + (i > 1 ? 12 : 0), 214);
        lv_obj_set_style_bg_color(s_digits[i], lv_color_black(), 0);
        lv_obj_set_style_bg_color(s_digits[i], lv_color_white(), LV_PART_SELECTED);
        lv_obj_set_style_text_color(s_digits[i], lv_color_white(), 0);
        lv_obj_set_style_text_color(s_digits[i], lv_color_black(), LV_PART_SELECTED);
        ui_apply_font(s_digits[i], UI_FONT_ROLE_BODY);
        lv_obj_set_height(s_digits[i], 96);
        lv_obj_add_event_cb(s_digits[i], duration_validity, LV_EVENT_VALUE_CHANGED, NULL);
    }
    lv_obj_t *colon = ui_label(p, ":");
    lv_obj_align(colon, LV_ALIGN_TOP_MID, 0, 250);
    s_save = ui_button(p, LV_I18N_APPS_SAVE, save_duration, NULL);
    lv_obj_set_size(s_save, 160, 48);
    lv_obj_align(s_save, LV_ALIGN_TOP_MID, 0, 326);
    lv_obj_add_state(s_save, LV_STATE_DISABLED);
    button(p, LV_I18N_BACK, 0, 386, back, 0);
    send(APP_UI_CMD_OPEN_APP);
    send(APP_UI_CMD_REQUEST_STATE);
    render();
    return ESP_OK;
}

static void notify(int id, const void *data)
{
    (void)data;
    if (id == UI_NOTIFY_LANG_CHANGED) {
        if (s_edit_duration) {
            for (unsigned i = 0; i < 4; ++i)
                ui_apply_font(s_digits[i], UI_FONT_ROLE_BODY);
        }
        render();
    }
}

static esp_err_t weather(lv_obj_t *p)
{
    return build(p, APP_ID_WEATHER, LV_I18N_MENU_WEATHER);
}

static esp_err_t pomodoro(lv_obj_t *p)
{
    return build(p, APP_ID_POMODORO, LV_I18N_MENU_POMODORO);
}

static esp_err_t codex(lv_obj_t *p)
{
    return build(p, APP_ID_CODEX_USAGE, LV_I18N_MENU_CODEX_USAGE);
}

const ui_menu_view_t ui_menu_weather_view = {
    .build = weather, .destroy = destroy, .notify = notify};
const ui_menu_view_t ui_menu_pomodoro_view = {
    .build = pomodoro, .destroy = destroy, .notify = notify};
const ui_menu_view_t ui_menu_codex_usage_view = {
    .build = codex, .destroy = destroy, .notify = notify};
static const ui_menu_view_t duration_view = {
    .build = duration_build, .destroy = destroy, .notify = notify};
