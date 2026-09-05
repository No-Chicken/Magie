#include "ui_menu_apps.h"
#include "app_bridge.h"
#include "ui_notify.h"
#include <stdio.h>
#include <string.h>

static lv_obj_t *s_text;
static app_id_t s_app;
static app_ui_msg_t s_state;
static bool s_has_state;

static void send(app_ui_command_type_t type)
{
    app_ui_command_t c = APP_UI_COMMAND_INITIALIZER(s_app, type);
    c.payload.open_app.app_id = s_app;
    (void)app_ui_command_post(&c);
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
    if (s_app == APP_ID_WEATHER) {
        const app_ui_weather_state_t *w = &s_state.payload.weather;
        snprintf(text, sizeof(text), "%s\n%.23s  %d C\n%.47s\n%.31s\n%s %u%%",
                 lv_i18n_get(LV_I18N_APPS_DEMO), w->name, w->temperature_c,
                 w->description, w->metric, lv_i18n_get(LV_I18N_APPS_HUMIDITY),
                 w->humidity_percent);
    } else if (s_app == APP_ID_POMODORO) {
        const app_ui_pomodoro_state_t *p = &s_state.payload.pomodoro;
        snprintf(text, sizeof(text), "%s  %lu:%02lu\n%s",
                 lv_i18n_get(p->phase == 0 ? LV_I18N_APPS_FOCUS
                                           : LV_I18N_APPS_BREAK),
                 (unsigned long)p->remaining_seconds / 60,
                 (unsigned long)p->remaining_seconds % 60,
                 lv_i18n_get(p->running ? LV_I18N_APPS_RUNNING
                                        : LV_I18N_APPS_PAUSED));
    } else {
        const app_ui_codex_usage_state_t *c = &s_state.payload.codex_usage;
        if (c->page == 0) {
            snprintf(text, sizeof(text), "%s · %.31s\n%s %lu%%\n%s %lu%%",
                     lv_i18n_get(LV_I18N_APPS_DEMO), c->plan,
                     lv_i18n_get(LV_I18N_APPS_SESSION),
                     (unsigned long)c->session_percent,
                     lv_i18n_get(LV_I18N_APPS_WEEK),
                     (unsigned long)c->weekly_percent);
        } else {
            snprintf(text, sizeof(text), "%s\n%s: %.15s",
                     lv_i18n_get(LV_I18N_APPS_DEMO),
                     lv_i18n_get(LV_I18N_APPS_TOKENS),
                     c->has_today ? c->token_text : "--");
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
    memset(&s_state, 0, sizeof(s_state));
}

static void notify(int id, const void *data)
{
    (void)data;
    if (id == UI_NOTIFY_LANG_CHANGED) {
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
