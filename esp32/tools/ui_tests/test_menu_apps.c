#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "subapps/ui_subapps.h"
#include "subapps/pomodoro/ui_menu_pomodoro.h"
#include "ui_helpers.h"
#include "ui_notify.h"
#include "app_bridge.h"
#include "ui_app_visual.h"

static app_ui_command_t commands[64];
static unsigned count;
static int post_result = ESP_OK;
int app_ui_command_post(const app_ui_command_t *c)
{
    commands[count++ % 64] = *c;
    return post_result;
}

static const app_ui_command_t *last_command(void)
{
    assert(count > 0);
    return &commands[(count - 1) % 64];
}
static unsigned command_count(void) { return count; }
const app_ui_command_t *test_apps_last_command(void) { return last_command(); }
unsigned test_apps_command_count(void) { return command_count(); }

void test_pomodoro_visual(void (*capture)(const char *));
void test_weather_visual(void (*capture)(const char *));
void test_codex_visual(void (*capture)(const char *),
                       const app_ui_command_t *(*last_command)(void),
                       unsigned (*command_count)(void));

static lv_obj_t *find_label(lv_obj_t *p, const char *text)
{
    if (lv_obj_check_type(p, &lv_label_class) &&
        strcmp(lv_label_get_text(p), text) == 0) return p;
    for (uint32_t i = 0; i < lv_obj_get_child_count(p); ++i) {
        lv_obj_t *found = find_label(lv_obj_get_child(p, i), text);
        if (found) return found;
    }
    return NULL;
}

static lv_obj_t *find_button(lv_obj_t *p, lv_i18n_key_t key)
{
    lv_obj_t *text = find_label(p, lv_i18n_get(key));
    assert(text);
    lv_obj_t *button = lv_obj_get_parent(text);
    assert(lv_obj_check_type(button, &lv_button_class));
    return button;
}

static lv_obj_t *find_shape(lv_obj_t *p, int width, int height, bool is_button)
{
    if (lv_obj_get_width(p) == width && lv_obj_get_height(p) == height &&
        lv_obj_has_flag(p, LV_OBJ_FLAG_CLICKABLE) &&
        (bool)lv_obj_check_type(p, &lv_button_class) == is_button) return p;
    for (uint32_t i = 0; i < lv_obj_get_child_count(p); ++i) {
        lv_obj_t *found = find_shape(lv_obj_get_child(p, i), width, height, is_button);
        if (found) return found;
    }
    return NULL;
}

static void click_timer(lv_obj_t *p)
{
    lv_obj_update_layout(p);
    lv_obj_t *target = find_shape(p, 260, 74, false);
    assert(target);
    lv_obj_send_event(target, LV_EVENT_CLICKED, NULL);
}

static void collect_rollers(lv_obj_t *p, lv_obj_t **rollers, unsigned *n)
{
    if (lv_obj_check_type(p, &lv_roller_class)) {
        assert(*n < 4);
        rollers[(*n)++] = p;
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(p); ++i)
        collect_rollers(lv_obj_get_child(p, i), rollers, n);
}

static void assert_no_duration_command(unsigned before)
{
    assert(count - before <= 64);
    for (unsigned i = before; i < count; ++i)
        assert(commands[i % 64].type != APP_UI_CMD_POMODORO_SET_DURATION);
}

static void custom_time(lv_obj_t *p, app_ui_msg_t *pm, unsigned seconds)
{
    unsigned before = count;
    click_timer(p);
    assert(commands[before % 64].type == APP_UI_CMD_POMODORO_PAUSE);
    lv_obj_t *save = find_button(p, LV_I18N_APPS_POMODORO_CONFIRM);
    ui_subapps_state(pm); /* Previously displayed paused state is not the reply. */
    assert(lv_obj_has_state(save, LV_STATE_DISABLED));
    lv_obj_t *rollers[4];
    unsigned n = 0;
    collect_rollers(p, rollers, &n);
    assert(n == 4);
    for (unsigned i = 0; i < n; ++i)
        assert(lv_obj_has_state(rollers[i], LV_STATE_DISABLED));
    pm->sequence++;
    app_ui_msg_t pending = *pm;
    pending.payload.pomodoro.running = 1;
    pending.payload.pomodoro.phase = 0;
    ui_subapps_state(&pending);
    assert(lv_obj_has_state(save, LV_STATE_DISABLED));
    pm->sequence++; /* This also exercises UINT32_MAX -> 0. */
    pm->payload.pomodoro.running = 0;
    ui_subapps_state(pm);
    unsigned initial = pm->payload.pomodoro.duration_seconds;
    if (initial > 5999U) initial = 5999U;
    unsigned initial_digits[] = {initial / 600, initial / 60 % 10,
                                 initial % 60 / 10, initial % 10};
    for (unsigned i = 0; i < n; ++i) {
        assert(!lv_obj_has_state(rollers[i], LV_STATE_DISABLED));
        assert(lv_roller_get_selected(rollers[i]) == initial_digits[i]);
        lv_roller_set_selected(rollers[i], 0, LV_ANIM_OFF);
    }
    lv_obj_send_event(rollers[3], LV_EVENT_VALUE_CHANGED, NULL);
    assert(lv_obj_has_state(save, LV_STATE_DISABLED));
    before = count;
    lv_obj_send_event(save, LV_EVENT_CLICKED, NULL);
    assert(count == before); /* Zero never reaches AppBridge, even synthetic clicks. */
    unsigned digits[] = {seconds / 600, seconds / 60 % 10, seconds % 60 / 10, seconds % 10};
    for (unsigned i = 0; i < n; ++i)
        lv_roller_set_selected(rollers[i], digits[i], LV_ANIM_OFF);
    lv_obj_send_event(rollers[3], LV_EVENT_VALUE_CHANGED, NULL);
    assert(!lv_obj_has_state(save, LV_STATE_DISABLED));
    ui_menu_host_set_active(false);
    before = count;
    lv_obj_send_event(save, LV_EVENT_CLICKED, NULL);
    lv_obj_send_event(find_button(p, LV_I18N_TRANSFER_CANCEL), LV_EVENT_CLICKED, NULL);
    assert(!ui_menu_host_back());
    assert(count == before);
    ui_menu_host_set_active(true);
    post_result = ESP_FAIL;
    lv_obj_send_event(save, LV_EVENT_CLICKED, NULL);
    assert(last_command()->type == APP_UI_CMD_POMODORO_SET_DURATION);
    assert(find_button(p, LV_I18N_APPS_POMODORO_CONFIRM) == save);
    post_result = ESP_OK;
    before = count;
    lv_obj_send_event(save, LV_EVENT_CLICKED, NULL);
    assert(commands[before % 64].type == APP_UI_CMD_POMODORO_SET_DURATION);
    assert(commands[before % 64].payload.pomodoro_duration.seconds == seconds);
    assert(commands[before % 64].payload.pomodoro_duration.phase == pm->payload.pomodoro.phase);
    assert(!find_label(p, lv_i18n_get(LV_I18N_APPS_POMODORO_CONFIRM)));
    ui_subapps_state(pm);
}

static void test_pomodoro_commands(void (*capture)(const char *))
{
    lv_i18n_init(LV_I18N_LANG_EN);
    post_result = ESP_OK;
    count = 0;
    lv_obj_t *p = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, 466, 466);
    assert(ui_menu_host_create(p, NULL) == ESP_OK);
    ui_menu_host_set_active(true);
    assert(ui_menu_host_push(&ui_menu_pomodoro_view) == ESP_OK);
    assert(commands[0].type == APP_UI_CMD_OPEN_APP && commands[0].app_id == APP_ID_POMODORO);
    assert(commands[1].type == APP_UI_CMD_REQUEST_STATE);
    app_ui_msg_t pm = APP_UI_MSG_INITIALIZER(APP_ID_POMODORO, APP_UI_STATE_POMODORO);
    pm.payload.pomodoro.remaining_seconds = 125;
    pm.payload.pomodoro.duration_seconds = 1500;
    pm.payload.pomodoro.focus_ordinal = 1;
    ui_subapps_state(&pm);
    assert(find_label(p, "02:05"));
    app_ui_msg_t invalid = pm;
    invalid.payload.pomodoro.remaining_seconds = 999;
    invalid.version++; ui_subapps_state(&invalid);
    invalid = pm; invalid.size--; ui_subapps_state(&invalid);
    invalid = pm; invalid.app_id = APP_ID_WEATHER; ui_subapps_state(&invalid);
    invalid = pm; invalid.type = APP_UI_STATE_CODEX_USAGE; ui_subapps_state(&invalid);
    assert(find_label(p, "02:05"));
    lv_obj_send_event(find_button(p, LV_I18N_APPS_START), LV_EVENT_CLICKED, NULL);
    assert(last_command()->type == APP_UI_CMD_POMODORO_START);
    pm.sequence++; pm.payload.pomodoro.running = 1; ui_subapps_state(&pm);
    lv_obj_send_event(find_button(p, LV_I18N_APPS_PAUSE), LV_EVENT_CLICKED, NULL);
    assert(last_command()->type == APP_UI_CMD_POMODORO_PAUSE);
    pm.sequence++; pm.payload.pomodoro.running = 0; ui_subapps_state(&pm);
    lv_obj_update_layout(p);
    lv_obj_t *reset = find_shape(p, 52, 52, true);
    assert(reset);
    lv_obj_send_event(reset, LV_EVENT_CLICKED, NULL);
    assert(last_command()->type == APP_UI_CMD_POMODORO_RESET);
    post_result = ESP_FAIL;
    click_timer(p);
    assert(last_command()->type == APP_UI_CMD_POMODORO_PAUSE);
    assert(find_label(p, "Start") && !find_label(p, "Confirm"));
    post_result = ESP_OK;
    custom_time(p, &pm, 1);
    pm.payload.pomodoro.duration_seconds = UINT32_MAX;
    ui_subapps_state(&pm);
    custom_time(p, &pm, 5999); /* Oversize reply initializes to 99:59. */
    pm.payload.pomodoro.duration_seconds = 1500;
    pm.payload.pomodoro.phase = 2;
    pm.sequence = UINT32_MAX - 1;
    ui_subapps_state(&pm);
    assert(find_label(p, "Long break"));
    custom_time(p, &pm, 90);
    assert(pm.sequence == 0);

    const char *main_paths[] = {"build/ui_tests/pomodoro_main_en.bmp",
        "build/ui_tests/pomodoro_main_zh.bmp", "build/ui_tests/pomodoro_main_ja.bmp"};
    for (unsigned lang = 0; lang < 3; ++lang) {
        lv_i18n_init((lv_i18n_lang_t)lang);
        ui_menu_host_notify(UI_NOTIFY_LANG_CHANGED, NULL);
        assert(find_label(p, lv_i18n_get(LV_I18N_MENU_POMODORO)));
        assert(find_label(p, lv_i18n_get(LV_I18N_APPS_LONG_BREAK)));
        lv_obj_update_layout(p);
        capture(main_paths[lang]);
    }
    click_timer(p);
    pm.sequence++;
    ui_subapps_state(&pm);
    const char *editor_paths[] = {"build/ui_tests/pomodoro_duration_en.bmp",
        "build/ui_tests/pomodoro_duration_zh.bmp", "build/ui_tests/pomodoro_duration_ja.bmp"};
    for (unsigned lang = 0; lang < 3; ++lang) {
        lv_i18n_init((lv_i18n_lang_t)lang);
        ui_menu_host_notify(UI_NOTIFY_LANG_CHANGED, NULL);
        assert(find_label(p, lv_i18n_get(LV_I18N_APPS_POMODORO_SET_DURATION)));
        lv_obj_update_layout(p);
        capture(editor_paths[lang]);
        lv_obj_t *rollers[4]; unsigned n = 0;
        collect_rollers(p, rollers, &n); assert(n == 4);
        lv_area_t save_area;
        lv_obj_get_coords(find_button(p, LV_I18N_APPS_POMODORO_CONFIRM), &save_area);
        unsigned expected[] = {2, 5, 0, 0};
        for (unsigned i = 0; i < n; ++i) {
            lv_area_t roller_area; lv_obj_get_coords(rollers[i], &roller_area);
            assert(roller_area.y2 < save_area.y1);
            assert(lv_roller_get_selected(rollers[i]) == expected[i]);
        }
    }
    unsigned before = count;
    assert(ui_menu_host_back()); /* KEY cancels only the duration child. */
    assert_no_duration_command(before);
    ui_subapps_state(&pm);
    assert(find_label(p, lv_i18n_get(LV_I18N_APPS_START)));
    assert(!find_label(p, lv_i18n_get(LV_I18N_APPS_POMODORO_CONFIRM)));
    click_timer(p); pm.sequence++; ui_subapps_state(&pm);
    before = count;
    lv_obj_send_event(find_button(p, LV_I18N_TRANSFER_CANCEL), LV_EVENT_CLICKED, NULL);
    assert_no_duration_command(before);
    ui_subapps_state(&pm);
    lv_i18n_init(LV_I18N_LANG_EN);
    ui_menu_host_notify(UI_NOTIFY_LANG_CHANGED, NULL);
    ui_menu_host_set_active(false);
    before = count;
    lv_obj_send_event(find_button(p, LV_I18N_APPS_START), LV_EVENT_CLICKED, NULL);
    lv_obj_update_layout(p); reset = find_shape(p, 52, 52, true); assert(reset);
    lv_obj_send_event(reset, LV_EVENT_CLICKED, NULL);
    click_timer(p);
    assert(count == before);
    ui_menu_host_set_active(true);
    assert(ui_menu_host_back());
    assert(last_command()->type == APP_UI_CMD_CLOSE_APP);
    ui_subapps_state(&pm); /* Queued after destroy. */
    assert(ui_menu_host_push(&ui_menu_pomodoro_view) == ESP_OK);
    assert(ui_menu_host_back());
    ui_menu_host_destroy();
    lv_obj_delete(p);
    puts("PASS Pomodoro commands, paused ACK, sequence wrap, 0/1/5999 duration, failure, language and KEY");
}

void test_menu_apps(void (*capture)(const char *))
{
    /* First-boot Launcher must render without mounting or loading an App. */
    const lv_font_fmt_txt_dsc_t *private_font = ui_app_font(16)->dsc;
    assert(private_font->glyph_bitmap == NULL);
    lv_i18n_init(LV_I18N_LANG_ZH);
    lv_obj_t *startup = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(startup); lv_obj_set_size(startup,466,466); ui_style_screen(startup);
    assert(ui_menu_host_create(startup,NULL)==ESP_OK);
    ui_menu_host_set_active(true);
    lv_obj_t *root = lv_obj_get_child(lv_obj_get_child(startup,0),0);
    lv_obj_t *track = lv_obj_get_child(root,2);
    lv_obj_update_layout(startup);
    unsigned ids[] = {UI_MENU_POMODORO, UI_MENU_CODEX_USAGE, UI_MENU_HOME};
    const char *shots[] = {"build/ui_tests/launcher_pomodoro_icon.bmp",
        "build/ui_tests/launcher_quota_icon.bmp", "build/ui_tests/launcher_home_clean.bmp"};
    for (unsigned i=0;i<3;i++) {
        unsigned index = UI_MENU_COUNT + ids[i];
        lv_obj_t *icon = lv_obj_get_child(lv_obj_get_child(track,index),0);
        if (i<2) assert(!lv_obj_check_type(icon,&lv_label_class));
        lv_obj_scroll_to_x(track,index*150,LV_ANIM_OFF);
        for (unsigned tick=0;tick<60;tick++) { lv_tick_inc(10); lv_timer_handler(); }
        capture(shots[i]);
        assert(private_font->glyph_bitmap == NULL);
    }
    ui_menu_host_destroy(); lv_obj_delete(startup);
    assert(ui_app_fonts_init());
    lv_font_glyph_dsc_t glyph;
    assert(lv_font_get_glyph_dsc(ui_app_font(16), &glyph, 0x00B7, 0) && !glyph.is_placeholder);
    assert(lv_font_get_glyph_dsc(ui_app_font(58), &glyph, 0x00B0, 0) && !glyph.is_placeholder);
    /* Original 58 px App font's metrics must survive subsetting. */
    assert(ui_app_font(58)->line_height == 67 && ui_app_font(58)->base_line == 16);
    test_pomodoro_commands(capture);
    post_result = ESP_OK;
    test_pomodoro_visual(capture);
    test_weather_visual(capture);
    test_codex_visual(capture, last_command, command_count);
    puts("PASS three restored Menu apps: business and visual regression");
}
