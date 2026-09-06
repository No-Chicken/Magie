#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ui_helpers.h"
#include "subapps/codex_usage/ui_menu_codex_usage.h"
#include "app_bridge.h"
#include "ui_notify.h"

static lv_obj_t *label(lv_obj_t *root, const char *text)
{
    if (lv_obj_check_type(root, &lv_label_class) &&
        strcmp(lv_label_get_text(root), text) == 0) return root;
    for (uint32_t i = 0; i < lv_obj_get_child_count(root); ++i) {
        lv_obj_t *found = label(lv_obj_get_child(root, i), text);
        if (found) return found;
    }
    return NULL;
}

static lv_obj_t *arc(lv_obj_t *root)
{
    if (lv_obj_check_type(root, &lv_arc_class)) return root;
    for (uint32_t i = 0; i < lv_obj_get_child_count(root); ++i) {
        lv_obj_t *found = arc(lv_obj_get_child(root, i));
        if (found) return found;
    }
    return NULL;
}

/* The shared command stub supplies these readers; this file owns no globals
 * from the other App tests and can be run independently after LVGL init. */
void test_codex_visual(void (*capture)(const char *),
                       const app_ui_command_t *(*last_command)(void),
                       unsigned (*command_count)(void))
{
    lv_i18n_init(LV_I18N_LANG_EN);
    lv_obj_t *p = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, 466, 466);
    assert(ui_menu_host_create(p, NULL) == ESP_OK);
    ui_menu_host_set_active(true);
    assert(ui_menu_host_push(&ui_menu_codex_usage_view) == ESP_OK);
    assert(last_command()->type == APP_UI_CMD_REQUEST_STATE);
    app_ui_msg_t m = APP_UI_MSG_INITIALIZER(APP_ID_CODEX_USAGE, APP_UI_STATE_CODEX_USAGE);
    m.payload.codex_usage.session_percent = 42;
    m.payload.codex_usage.weekly_percent = 17;
    strcpy(m.payload.codex_usage.plan, "Plus");
    ui_menu_codex_usage_state(&m);
    lv_tick_inc(500);
    lv_timer_handler();
    lv_obj_update_layout(p);
    lv_obj_t *ring = arc(p);
    assert(ring && lv_obj_get_width(ring) == 238 && lv_obj_get_height(ring) == 238);
    assert(lv_arc_get_value(ring) == 42);
    lv_obj_t *value = label(p, "42%");
    assert(value && lv_obj_get_style_text_font(value, 0) ==
           ui_font_get(UI_FONT_ROLE_MENU_TITLE)->font);
    assert(lv_obj_get_style_text_line_space(value, 0) ==
           ui_font_get(UI_FONT_ROLE_MENU_TITLE)->line_space);
    assert(label(p, "Current window") && label(p, "Weekly 17%"));
    app_ui_msg_t wrong = m;
    wrong.type = APP_UI_STATE_POMODORO;
    wrong.payload.codex_usage.session_percent = 99;
    ui_menu_codex_usage_state(&wrong);
    assert(label(p, "42%") && !label(p, "99%"));
    wrong = m; wrong.version++; ui_menu_codex_usage_state(&wrong);
    wrong = m; wrong.size--; ui_menu_codex_usage_state(&wrong);
    wrong = m; wrong.app_id = APP_ID_WEATHER; ui_menu_codex_usage_state(&wrong);
    assert(label(p, "42%"));
    lv_obj_t *refresh = lv_obj_get_parent(label(p, "Refresh demo"));
    lv_obj_send_event(refresh, LV_EVENT_CLICKED, NULL);
    assert(last_command()->type == APP_UI_CMD_CODEX_USAGE_REFRESH);
    ui_menu_host_set_active(false);
    unsigned before = command_count();
    lv_obj_send_event(refresh, LV_EVENT_CLICKED, NULL);
    assert(command_count() == before);
    ui_menu_host_set_active(true);
    /* Indicator buttons are the final two children of the App face. */
    lv_obj_t *face = lv_obj_get_parent(ring);
    lv_obj_t *next = lv_obj_get_child(face, -1);
    lv_obj_t *previous = lv_obj_get_child(face, -2);
    lv_obj_send_event(next, LV_EVENT_CLICKED, NULL);
    assert(last_command()->type == APP_UI_CMD_CODEX_USAGE_NEXT_PAGE);
    m.payload.codex_usage.page = 1;
    m.payload.codex_usage.has_today = 1;
    strcpy(m.payload.codex_usage.token_text, "123K");
    ui_menu_codex_usage_state(&m);
    assert(lv_obj_has_flag(ring, LV_OBJ_FLAG_HIDDEN) && label(p, "123K"));
    lv_obj_send_event(previous, LV_EVENT_CLICKED, NULL);
    assert(last_command()->type == APP_UI_CMD_CODEX_USAGE_PREVIOUS_PAGE);
    m.payload.codex_usage.has_today = 0;
    m.payload.codex_usage.status = 1;
    ui_menu_codex_usage_state(&m);
    assert(label(p, "No data") && label(p, "Partial data"));
    m.payload.codex_usage.status = 2;
    ui_menu_codex_usage_state(&m);
    assert(label(p, "Login required"));
    m.payload.codex_usage.status = 3;
    ui_menu_codex_usage_state(&m);
    assert(label(p, "Unavailable"));
    m.payload.codex_usage.status = 0;
    m.payload.codex_usage.session_percent = UINT32_MAX;
    ui_menu_codex_usage_state(&m);
    lv_tick_inc(500); lv_timer_handler();
    assert(lv_arc_get_value(ring) == 100 && label(p, "100%"));
    m.payload.codex_usage.session_percent = 42;
    const char *shots[] = {"build/ui_tests/codex_original_en.bmp",
                          "build/ui_tests/codex_original_zh.bmp",
                          "build/ui_tests/codex_original_ja.bmp"};
    for (unsigned lang = 0; lang < 3; ++lang) {
        lv_i18n_init((lv_i18n_lang_t)lang);
        ui_menu_host_notify(UI_NOTIFY_LANG_CHANGED, NULL);
        assert(label(p, lv_i18n_get(LV_I18N_APPS_TODAY_TOKENS)));
        lv_obj_t *tokens = label(p, lv_i18n_get(LV_I18N_APPS_NO_DATA));
        assert(tokens && lv_obj_get_style_text_font(tokens, 0) ==
               ui_font_get(UI_FONT_ROLE_TITLE)->font);
        assert(lv_obj_get_style_text_line_space(tokens, 0) ==
               ui_font_get(UI_FONT_ROLE_TITLE)->line_space);
        char plan[64];
        snprintf(plan, sizeof(plan), "%s / Plus", lv_i18n_get(LV_I18N_APPS_DEMO));
        assert(label(p, plan));
        m.payload.codex_usage.page = 0;
        ui_menu_codex_usage_state(&m);
        lv_tick_inc(500); lv_timer_handler(); lv_obj_update_layout(p);
        capture(shots[lang]);
        m.payload.codex_usage.page = 1;
        ui_menu_codex_usage_state(&m);
    }
    assert(ui_menu_host_back());
    assert(last_command()->type == APP_UI_CMD_CLOSE_APP);
    ui_menu_codex_usage_state(&m); /* queued after destroy */
    ui_menu_codex_usage_view.notify(UI_NOTIFY_LANG_CHANGED, NULL);
    ui_menu_codex_usage_view.destroy(); /* repeated cleanup */
    assert(ui_menu_host_push(&ui_menu_codex_usage_view) == ESP_OK);
    ui_menu_codex_usage_state(&m);
    assert(label(p, lv_i18n_get(LV_I18N_APPS_NO_DATA)));
    ui_menu_host_destroy();
    ui_menu_codex_usage_state(&m);
    lv_tick_inc(500); lv_timer_handler();
    lv_obj_delete(p);
    puts("PASS restored Codex ring, typed state, tokens, paging, language, inactivity and destruction");
}
