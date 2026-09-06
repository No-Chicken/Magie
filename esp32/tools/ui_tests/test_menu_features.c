#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "src/misc/lv_text_private.h"
#include "menu/views/ui_menu_views.h"
#include "lv_lib_sheet.h"
#include "ui_fonts.h"
#include "ui_notify.h"
#include "svc_pomodoro.h"
#include "svc_codex_usage.h"

static unsigned weather_condition, random_call;
uint32_t esp_random(void)
{
    /* 服务仍执行三次抽样；测试指定编号覆盖全部原生黑白图标。 */
    unsigned part = random_call++ % 3;
    return part == 0 ? weather_condition : part == 1 ? 26 : 24;
}
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
static lv_obj_t *feature_sheet;
static void (*advance_time)(int);
static void (*move_pointer)(int, int, bool);
static void sheet_state(lv_obj_t *sheet, lv_lib_sheet_state_t state)
{
    (void)sheet;
    ui_menu_host_set_active(state == LV_LIB_SHEET_SETTLED_BOTTOM);
    if (state == LV_LIB_SHEET_SETTLED_HOME) ui_menu_host_reset();
}
static void swipe_enabled(bool enabled)
{ lv_obj_set_scroll_dir(feature_sheet, enabled ? LV_DIR_VER : LV_DIR_NONE); }
static void home(void)
{ lv_lib_sheet_set_position(feature_sheet, LV_LIB_SHEET_POS_HOME, true); }
static lv_obj_t *find_text(lv_obj_t *parent, const char *text)
{
    if (lv_obj_has_flag(parent, LV_OBJ_FLAG_HIDDEN)) return NULL;
    if (lv_obj_check_type(parent, &lv_label_class) && !strcmp(lv_label_get_text(parent), text)) return parent;
    for (uint32_t i = 0; i < lv_obj_get_child_count(parent); ++i) {
        lv_obj_t *found = find_text(lv_obj_get_child(parent, i), text);
        if (found) return found;
    }
    return NULL;
}
static lv_obj_t *find_type(lv_obj_t *parent, const lv_obj_class_t *type)
{
    if (lv_obj_has_flag(parent, LV_OBJ_FLAG_HIDDEN)) return NULL;
    if (lv_obj_check_type(parent, type)) return parent;
    for (uint32_t i = 0; i < lv_obj_get_child_count(parent); ++i) {
        lv_obj_t *found = find_type(lv_obj_get_child(parent, i), type);
        if (found) return found;
    }
    return NULL;
}
static bool has_background(lv_obj_t *parent, uint32_t rgb)
{
    if (lv_color_eq(lv_obj_get_style_bg_color(parent, 0), lv_color_hex(rgb)) &&
        lv_obj_get_style_bg_opa(parent, 0) == LV_OPA_COVER) return true;
    for (uint32_t i = 0; i < lv_obj_get_child_count(parent); ++i)
        if (has_background(lv_obj_get_child(parent, i), rgb)) return true;
    return false;
}
static void tap(lv_obj_t *object)
{
    CHECK(object);
    lv_obj_update_layout(object);
    lv_area_t a; lv_obj_get_coords(object, &a);
    int x = (a.x1 + a.x2) / 2, y = (a.y1 + a.y2) / 2;
    move_pointer(x, y, true); move_pointer(x, y, false); advance_time(60);
}
static void click(lv_obj_t *screen, const char *text) { tap(find_text(screen, text)); }
static void drag(int x, int y, int dx, int dy)
{
    move_pointer(x, y, true);
    for (int i = 1; i <= 8; ++i) move_pointer(x + dx * i / 8, y + dy * i / 8, true);
    move_pointer(x + dx, y + dy, false); advance_time(600);
}
static void fonts_are_original(lv_obj_t *parent)
{
    if (lv_obj_check_type(parent, &lv_label_class)) {
        const lv_font_t *font = lv_obj_get_style_text_font(parent, 0);
        bool known = false;
        for (int role = 0; role < UI_FONT_ROLE_COUNT; ++role)
            known |= font == ui_font_get((ui_font_role_t)role)->font;
        extern const lv_font_t ui_font_iconfont96;
        known |= font == &ui_font_iconfont96;
        CHECK(known);
        const char *copy = lv_label_get_text(parent);
        uint32_t offset = 0;
        while (copy[offset]) {
            uint32_t codepoint = lv_text_encoded_next(copy, &offset);
            if (codepoint < 32) continue;
            lv_font_glyph_dsc_t glyph;
            bool present = lv_font_get_glyph_dsc(font, &glyph, codepoint, 0) && !glyph.is_placeholder;
            if (!present) fprintf(stderr, "Missing U+%04X in label %s (line height %u)\n", codepoint, copy, font->line_height);
            CHECK(present);
        }
        if (lv_label_get_long_mode(parent) == LV_LABEL_LONG_DOT) {
            lv_obj_update_layout(parent);
            lv_point_t size;
            lv_text_get_size(&size, copy, font, lv_obj_get_style_text_letter_space(parent, 0),
                lv_obj_get_style_text_line_space(parent, 0), LV_COORD_MAX, LV_TEXT_FLAG_NONE);
            CHECK(size.x <= lv_obj_get_content_width(parent));
        }
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(parent); ++i)
        fonts_are_original(lv_obj_get_child(parent, i));
}
static unsigned collect_rollers(lv_obj_t *parent, lv_obj_t **out, unsigned count)
{
    if (lv_obj_check_type(parent, &lv_roller_class) && count < 4) out[count++] = parent;
    for (uint32_t i = 0; i < lv_obj_get_child_count(parent); ++i)
        count = collect_rollers(lv_obj_get_child(parent, i), out, count);
    return count;
}
static void check_languages(lv_obj_t *screen, const char *page, void (*capture)(const char *))
{
    for (int lang = 0; lang < LV_I18N_LANG_COUNT; ++lang) {
        lv_i18n_set_lang((lv_i18n_lang_t)lang); ui_menu_host_notify(UI_NOTIFY_LANG_CHANGED, NULL);
        /* Home translates its screen after notifying the child View. */
        ui_retranslate(screen);
        if (!strcmp(page, "pomodoro_running")) CHECK(find_text(screen, _(LV_I18N_POMODORO_PAUSE)));
        fonts_are_original(screen);
        lv_obj_t *refresh = find_text(screen, _(LV_I18N_MENU_REFRESH));
        if (refresh) {
            lv_area_t a, b; lv_obj_update_layout(refresh);
            lv_obj_get_coords(refresh, &a); lv_obj_get_content_coords(lv_obj_get_parent(refresh), &b);
            CHECK(a.x1 >= b.x1 && a.x2 <= b.x2 && a.y1 >= b.y1 && a.y2 <= b.y2);
        }
        char path[128]; snprintf(path, sizeof(path), "build/ui_tests/ported_%s_%d.bmp", page, lang);
        capture(path);
        if (!strcmp(page, "duration")) CHECK(find_text(screen, _(LV_I18N_TRANSFER_CANCEL)));
    }
    lv_i18n_set_lang(LV_I18N_LANG_EN); ui_menu_host_notify(UI_NOTIFY_LANG_CHANGED, NULL);
}
void test_menu_features(void (*advance)(int), void (*capture)(const char *), void (*move)(int, int, bool))
{
    advance_time = advance; move_pointer = move;
    lv_obj_t *screen = lv_screen_active();
    lv_i18n_init(LV_I18N_LANG_EN); ui_style_screen(screen);
    feature_sheet = lv_lib_sheet_create(screen, 466); CHECK(feature_sheet);
    CHECK(ui_menu_host_create(lv_lib_sheet_get_bottom_content(feature_sheet), home) == ESP_OK);
    lv_lib_sheet_set_state_cb(feature_sheet, sheet_state); ui_menu_host_set_swipe_cb(swipe_enabled);
    lv_lib_sheet_set_position(feature_sheet, LV_LIB_SHEET_POS_BOTTOM, false); advance(200);
    CHECK(ui_menu_host_push(&ui_menu_pomodoro_view) == ESP_OK);
    CHECK(has_background(screen, 0x000000)); CHECK(has_background(screen, 0xFFFFFF)); CHECK(find_text(screen, "25:00"));
    check_languages(screen, "pomodoro", capture);
    click(screen, "Start"); advance(1100); CHECK(find_text(screen, "24:59"));
    check_languages(screen, "pomodoro_running", capture);
    click(screen, "24:59");
    svc_pomodoro_status_t state;
    CHECK(svc_pomodoro_status_get(&state) == ESP_OK && !state.running);
    uint32_t paused = state.remaining_seconds;
    advance(2000); CHECK(svc_pomodoro_status_get(&state) == ESP_OK && state.remaining_seconds == paused);
    lv_obj_t *rollers[4]; CHECK(collect_rollers(screen, rollers, 0) == 4);
    check_languages(screen, "duration", capture);
    lv_obj_update_layout(screen);
    lv_area_t r; lv_obj_get_coords(rollers[1], &r);
    uint32_t selected = lv_roller_get_selected(rollers[1]);
    drag((r.x1 + r.x2) / 2, (r.y1 + r.y2) / 2, 0, -38);
    CHECK(lv_roller_get_selected(rollers[1]) != selected); CHECK(!lv_lib_sheet_is_home(feature_sheet));
    click(screen, "Cancel");
    CHECK(svc_pomodoro_status_get(&state) == ESP_OK && state.duration_seconds == 1500 && !state.running);
    click(screen, "24:59"); CHECK(collect_rollers(screen, rollers, 0) == 4);
    for (unsigned i = 0; i < 4; ++i) lv_roller_set_selected(rollers[i], 0, LV_ANIM_OFF);
    lv_obj_send_event(rollers[3], LV_EVENT_VALUE_CHANGED, NULL);
    CHECK(lv_obj_has_state(lv_obj_get_parent(find_text(screen, "Confirm")), LV_STATE_DISABLED));
    CHECK(find_text(screen, "At least 1 second"));
    lv_roller_set_selected(rollers[3], 3, LV_ANIM_OFF);
    lv_obj_send_event(rollers[3], LV_EVENT_VALUE_CHANGED, NULL);
    click(screen, "Confirm"); CHECK(find_text(screen, "00:03"));
    click(screen, "Start"); CHECK(ui_menu_host_back()); advance(3100);
    CHECK(ui_menu_host_push(&ui_menu_pomodoro_view) == ESP_OK); CHECK(find_text(screen, "05:00"));
    CHECK(svc_pomodoro_status_get(&state) == ESP_OK && !state.running && state.phase == SVC_POMODORO_BREAK);
    ui_menu_host_pop();
    CHECK(ui_menu_host_push(&ui_menu_codex_usage_view) == ESP_OK); CHECK(has_background(screen, 0x000000)); CHECK(find_type(screen, &lv_bar_class));
    advance(500); check_languages(screen, "codex_quota", capture);
    drag(325, 235, -165, 4); CHECK(find_text(screen, "Today tokens")); CHECK(!lv_lib_sheet_is_home(feature_sheet));
    check_languages(screen, "codex_tokens", capture);
    click(screen, "Refresh"); CHECK(find_text(screen, "No data"));
    drag(150, 235, 165, -2); CHECK(find_text(screen, "Current window"));
    move(253, 441, true); move(253, 441, false); advance(100); CHECK(find_text(screen, "Today tokens"));
    click(screen, "Refresh"); CHECK(!find_text(screen, "Ready")); CHECK(!find_text(screen, "Offline Demo"));
    click(screen, "Refresh"); CHECK(find_text(screen, "Unavailable")); CHECK(find_text(screen, "No data"));
    click(screen, "Refresh"); CHECK(find_text(screen, "Login required")); CHECK(find_text(screen, "No data"));
    ui_menu_host_pop();
    for (unsigned scene = 0; scene < 8; ++scene) {
        weather_condition = scene; CHECK(ui_menu_host_push(&ui_menu_weather_view) == ESP_OK);
        CHECK(!find_type(screen, &lv_image_class)); CHECK(find_text(screen, "Current weather"));
        advance(800); char page[40]; snprintf(page, sizeof(page), "weather_%u", scene);
        check_languages(screen, page, capture);
        weather_condition = (scene + 1) % 8; click(screen, "Demo data"); CHECK(!find_type(screen, &lv_image_class));
        ui_menu_host_pop();
    }
    /* Every child and the editor returns upward to Launcher, not Home.
     * Rolling a digit retains its vertical gesture for the full press. */
    const ui_menu_view_t *views[] = {&ui_menu_pomodoro_view, &ui_menu_codex_usage_view, &ui_menu_weather_view};
    for (unsigned i = 0; i < 3; ++i) {
        CHECK(ui_menu_host_push(views[i]) == ESP_OK); advance(100); drag(410, 310, 0, -150);
        fprintf(stderr, "Checking upward return for View %u\n", i);
        CHECK(!lv_lib_sheet_is_home(feature_sheet)); CHECK(!ui_menu_host_back());
    }
    CHECK(ui_menu_host_push(&ui_menu_pomodoro_view) == ESP_OK);
    click(screen, "05:00"); drag(410, 310, 0, -150);
    CHECK(!lv_lib_sheet_is_home(feature_sheet)); CHECK(!ui_menu_host_back());
    weather_condition = 0; CHECK(ui_menu_host_push(&ui_menu_weather_view) == ESP_OK);
    lv_obj_t *old_title = find_text(screen, "Current weather"); CHECK(old_title);
    ui_menu_host_destroy(); advance(700);
    CHECK(lv_obj_is_valid(old_title)); CHECK(!strcmp(lv_label_get_text(old_title), "Current weather"));
    lv_lib_sheet_set_state_cb(feature_sheet, NULL); lv_obj_clean(screen); feature_sheet = NULL;
    lv_i18n_init(LV_I18N_LANG_EN);
    for (int i = 0; i < 12; ++i) {
        CHECK(ui_menu_host_create(screen, NULL) == ESP_OK); ui_menu_host_set_active(true); weather_condition = i % 8;
        CHECK(ui_menu_host_push(&ui_menu_weather_view) == ESP_OK);
        advance(60); ui_menu_host_destroy(); advance(80); lv_obj_clean(screen);
    }
    puts("PASS monochrome menu UI: main fonts/services, pointer rollers, upward return, quota copy and deferred lifetime");
}
