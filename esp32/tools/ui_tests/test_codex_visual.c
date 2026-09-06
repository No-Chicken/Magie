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

static lv_obj_t *bar(lv_obj_t *root)
{
    if (lv_obj_check_type(root, &lv_bar_class)) return root;
    for (uint32_t i = 0; i < lv_obj_get_child_count(root); ++i) {
        lv_obj_t *found = bar(lv_obj_get_child(root, i));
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
    lv_obj_t *usage = bar(p);
    assert(usage && lv_obj_get_width(usage) == 240 && lv_obj_get_height(usage) == 6);
    assert(lv_bar_get_value(usage) == 42);
    assert(lv_color_to_u32(lv_obj_get_style_bg_color(usage, LV_PART_INDICATOR)) ==
           lv_color_to_u32(lv_color_white()));
    lv_obj_t *value = label(p, "42%");
    assert(value && lv_obj_get_style_text_font(value, 0) ==
           ui_font_get(UI_FONT_ROLE_MENU_TITLE)->font);
    assert(lv_obj_get_style_text_line_space(value, 0) ==
           ui_font_get(UI_FONT_ROLE_MENU_TITLE)->line_space);
    assert(label(p, "Current window") && label(p, "Weekly 17%"));
    const char *stable_value_text = lv_label_get_text(value);
    ui_menu_codex_usage_state(&m);
    assert(lv_label_get_text(value) == stable_value_text);
    assert(!lv_anim_get(usage, NULL));
    /* The old auto-width Refresh demo label overflows the 168 px capsule. */
    lv_obj_t *refresh = lv_obj_get_parent(label(p, lv_i18n_get(LV_I18N_APPS_REFRESH)));
    lv_area_t button_area, label_area;
    lv_obj_get_coords(refresh, &button_area);
    lv_obj_get_coords(lv_obj_get_child(refresh, 0), &label_area);
    assert(label_area.x1 >= button_area.x1 + 16 && label_area.x2 <= button_area.x2 - 16);
    assert(!label(p, "Ready") && !label(p, "Demo data / Plus") && !label(p, "Refresh demo"));
    assert(lv_obj_get_width(refresh) == 168 && lv_obj_get_height(refresh) == 56);
    assert(lv_obj_get_style_shadow_width(refresh, 0) == 0);
    assert(lv_color_to_u32(lv_obj_get_style_bg_color(refresh, 0)) ==
           lv_color_to_u32(lv_color_white()));
    assert(lv_obj_get_style_text_font(lv_obj_get_child(refresh, 0), 0) ==
           ui_font_get(UI_FONT_ROLE_BODY)->font);
    app_ui_msg_t wrong = m;
    wrong.type = APP_UI_STATE_POMODORO;
    wrong.payload.codex_usage.session_percent = 99;
    ui_menu_codex_usage_state(&wrong);
    assert(label(p, "42%") && !label(p, "99%"));
    wrong = m; wrong.version++; ui_menu_codex_usage_state(&wrong);
    wrong = m; wrong.size--; ui_menu_codex_usage_state(&wrong);
    wrong = m; wrong.app_id = APP_ID_WEATHER; ui_menu_codex_usage_state(&wrong);
    assert(label(p, "42%"));
    lv_obj_send_event(refresh, LV_EVENT_CLICKED, NULL);
    assert(last_command()->type == APP_UI_CMD_CODEX_USAGE_REFRESH);
    ui_menu_host_set_active(false);
    unsigned before = command_count();
    lv_obj_send_event(refresh, LV_EVENT_CLICKED, NULL);
    assert(command_count() == before);
    ui_menu_host_set_active(true);
    /* Indicator buttons are the final two children of the App face. */
    lv_obj_t *face = lv_obj_get_parent(usage);
    assert(lv_color_to_u32(lv_obj_get_style_bg_color(face, 0)) ==
           lv_color_to_u32(lv_color_black()));
    lv_obj_t *next = lv_obj_get_child(face, -1);
    lv_obj_t *previous = lv_obj_get_child(face, -2);
    assert(lv_obj_get_width(next) == 44 && lv_obj_get_height(next) == 44);
    assert(lv_obj_get_width(previous) == 44 && lv_obj_get_height(previous) == 44);
    lv_obj_send_event(next, LV_EVENT_CLICKED, NULL);
    assert(last_command()->type == APP_UI_CMD_CODEX_USAGE_NEXT_PAGE);
    m.payload.codex_usage.session_percent = 80;
    ui_menu_codex_usage_state(&m);
    assert(lv_anim_get(usage, NULL));
    lv_tick_inc(110); lv_timer_handler();
    int32_t midpoint = lv_bar_get_value(usage);
    assert(midpoint > 42 && midpoint < 80);
    ui_menu_codex_usage_state(&m); /* identical snapshots do not restart motion */
    lv_tick_inc(120); lv_timer_handler();
    assert(lv_bar_get_value(usage) == 80 && !lv_anim_get(usage, NULL));
    m.payload.codex_usage.session_percent = 60;
    ui_menu_codex_usage_state(&m);
    m.payload.codex_usage.page = 1;
    m.payload.codex_usage.has_today = 1;
    strcpy(m.payload.codex_usage.token_text, "123K");
    ui_menu_codex_usage_state(&m);
    assert(lv_obj_has_flag(usage, LV_OBJ_FLAG_HIDDEN) && label(p, "123K"));
    assert(!lv_anim_get(usage, NULL));
    m.payload.codex_usage.page = 0;
    ui_menu_codex_usage_state(&m);
    assert(lv_anim_get(usage, NULL));
    lv_tick_inc(250); lv_timer_handler();
    assert(lv_bar_get_value(usage) == 60);
    m.payload.codex_usage.page = 1;
    ui_menu_codex_usage_state(&m);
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
    m.payload.codex_usage.page = 0;
    ui_menu_codex_usage_state(&m);
    assert(label(p, "--%") && !label(p, "80%"));
    assert(lv_obj_has_flag(usage, LV_OBJ_FLAG_HIDDEN) && lv_bar_get_value(usage) == 0);
    m.payload.codex_usage.status = UINT8_MAX;
    ui_menu_codex_usage_state(&m);
    assert(label(p, "Unavailable") && label(p, "--%"));
    assert(lv_obj_has_flag(usage, LV_OBJ_FLAG_HIDDEN) && lv_bar_get_value(usage) == 0);
    m.payload.codex_usage.status = 0;
    m.payload.codex_usage.session_percent = UINT32_MAX;
    ui_menu_codex_usage_state(&m);
    lv_tick_inc(500); lv_timer_handler();
    assert(lv_bar_get_value(usage) == 100 && label(p, "100%"));
    m.payload.codex_usage.session_percent = 42;
    const char *shots[] = {"build/ui_tests/codex_monochrome_en.bmp",
                          "build/ui_tests/codex_monochrome_zh.bmp",
                          "build/ui_tests/codex_monochrome_ja.bmp"};
    for (unsigned lang = 0; lang < 3; ++lang) {
        lv_i18n_init((lv_i18n_lang_t)lang);
        ui_menu_host_notify(UI_NOTIFY_LANG_CHANGED, NULL);
        assert(label(p, lv_i18n_get(LV_I18N_APPS_TODAY_TOKENS)));
        lv_obj_t *tokens = label(p, lv_i18n_get(LV_I18N_APPS_NO_DATA));
        assert(tokens && lv_obj_get_style_text_font(tokens, 0) ==
               ui_font_get(UI_FONT_ROLE_MENU_TITLE)->font);
        assert(lv_obj_get_style_text_line_space(tokens, 0) ==
               ui_font_get(UI_FONT_ROLE_MENU_TITLE)->line_space);
        assert(label(p, lv_i18n_get(LV_I18N_APPS_DEMO)));
        m.payload.codex_usage.page = 0;
        ui_menu_codex_usage_state(&m);
        lv_tick_inc(500); lv_timer_handler(); lv_obj_update_layout(p);
        lv_obj_t *caption = label(p, lv_i18n_get(LV_I18N_APPS_REFRESH));
        assert(caption);
        lv_obj_get_coords(refresh, &button_area);
        lv_obj_get_coords(caption, &label_area);
        assert(label_area.x1 >= button_area.x1 + 16 && label_area.x2 <= button_area.x2 - 16);
        assert(label_area.y1 >= button_area.y1 + 8 && label_area.y2 <= button_area.y2 - 8);
        lv_point_t measured;
        lv_text_get_size(&measured, lv_label_get_text(caption),
            lv_obj_get_style_text_font(caption, 0), lv_obj_get_style_text_letter_space(caption, 0),
            lv_obj_get_style_text_line_space(caption, 0), LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        assert(measured.x <= lv_obj_get_width(caption)); /* no ellipsis or clipped glyphs */
        assert(!label(p, lv_i18n_get(LV_I18N_APPS_READY)));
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
    puts("PASS monochrome Codex bar, typed state, tokens, paging, language, inactivity and destruction");
}
