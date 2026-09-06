#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "subapps/weather/ui_menu_weather.h"
#include "ui_notify.h"
#include "ui_helpers.h"

static lv_obj_t *weather_label(lv_obj_t *root, const char *text)
{
    if (lv_obj_check_type(root, &lv_label_class) &&
        strcmp(lv_label_get_text(root), text) == 0) return root;
    for (uint32_t i = 0; i < lv_obj_get_child_count(root); ++i) {
        lv_obj_t *found = weather_label(lv_obj_get_child(root, i), text);
        if (found) return found;
    }
    return NULL;
}

/* Called with the existing real LVGL display and AppBridge stub initialized. */
void test_weather_visual(void (*capture)(const char *))
{
    lv_obj_t *parent = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(parent);
    lv_obj_set_size(parent, 466, 466);
    assert(ui_menu_host_create(parent, NULL) == ESP_OK);
    ui_menu_host_set_active(true);
    assert(ui_menu_host_push(&ui_menu_weather_view) == ESP_OK);
    lv_obj_t *host = lv_obj_get_child(parent, 0);
    lv_obj_t *view = lv_obj_get_child(host, 1);
    lv_obj_t *scene = lv_obj_get_child(view, 0);
    static const unsigned counts[] = {1, 3, 2, 6, 7, 7, 6, 1};
    static const uint32_t colors[] = {0x245B68, 0x465A70, 0x24395A,
                                    0x7097B5, 0x6D645A, 0x2B3440};
    app_ui_msg_t message = APP_UI_MSG_INITIALIZER(APP_ID_WEATHER, APP_UI_STATE_WEATHER);
    strcpy(message.payload.weather.name, "Sunny");
    strcpy(message.payload.weather.description, "Paper weather");
    strcpy(message.payload.weather.metric, "12:00");
    message.payload.weather.temperature_c = 23;
    for (unsigned i = 0; i < 8; ++i) {
        message.sequence++;
        message.payload.weather.condition = i;
        message.payload.weather.theme = i % 6;
        ui_menu_weather_state(&message);
        lv_obj_update_layout(parent);
        assert(lv_obj_get_child_count(scene) == counts[i]);
        assert(lv_color_eq(lv_obj_get_style_bg_color(view, 0), lv_color_hex(colors[i % 6])));
        lv_obj_t *temperature = weather_label(view, "23 C");
        assert(temperature && lv_obj_get_style_text_font(temperature, 0) ==
               ui_font_get(UI_FONT_ROLE_MENU_TITLE)->font);
        assert(lv_obj_get_style_text_line_space(temperature, 0) ==
               ui_font_get(UI_FONT_ROLE_MENU_TITLE)->line_space);
        assert(weather_label(view, "Paper weather"));
        assert(weather_label(view, lv_i18n_get(LV_I18N_APPS_DEMO)));
        for (unsigned j = 0; j < counts[i]; ++j) {
            lv_obj_t *object = lv_obj_get_child(scene, j);
            assert(lv_obj_check_type(object, &lv_image_class));
            const lv_image_dsc_t *art = lv_image_get_src(object);
            assert(art && art->data && art->header.cf == LV_COLOR_FORMAT_ARGB8888);
            assert(art->data_size == art->header.stride * art->header.h);
            assert(!lv_obj_has_flag(object, LV_OBJ_FLAG_CLICKABLE));
        }
        if (capture) {
            char path[96];
            snprintf(path, sizeof(path), "build/ui_tests/weather_scene_%u.bmp", i);
            capture(path);
        }
    }
    /* Wrong union, inactive delivery and stale sequence cannot replace art. */
    message.payload.weather.temperature_c = 99;
    message.type = APP_UI_STATE_CODEX_USAGE;
    ui_menu_weather_state(&message);
    assert(!weather_label(view, "99 C"));
    message.type = APP_UI_STATE_WEATHER;
    ui_menu_host_set_active(false);
    message.sequence++;
    ui_menu_weather_state(&message);
    assert(!weather_label(view, "99 C"));
    ui_menu_host_set_active(true);
    message.sequence -= 2;
    ui_menu_weather_state(&message);
    assert(!weather_label(view, "99 C"));
    message.sequence += 3;
    message.payload.weather.status = APP_UI_WEATHER_STATUS_ERROR;
    ui_menu_weather_state(&message);
    assert(lv_obj_get_child_count(scene) == 0);
    assert(weather_label(view, lv_i18n_get(LV_I18N_APPS_UNAVAILABLE)));
    message.sequence++;
    message.payload.weather.status = APP_UI_WEATHER_STATUS_READY;
    message.payload.weather.condition = 0;
    ui_menu_weather_state(&message);
    assert(lv_obj_get_child_count(scene) == 1);
    lv_obj_t *sun = lv_obj_get_child(scene, 0);
    assert(lv_anim_get(sun, NULL));
    const lv_image_dsc_t *pixels = lv_image_get_src(sun);
    for (unsigned lang = 0; lang < LV_I18N_LANG_COUNT; ++lang) {
        lv_i18n_init((lv_i18n_lang_t)lang);
        ui_menu_host_notify(UI_NOTIFY_LANG_CHANGED, NULL);
        assert(lv_image_get_src(sun) == pixels);
        lv_obj_t *name = weather_label(view, "Sunny");
        assert(name && lv_obj_get_style_text_font(name, 0) ==
               ui_font_get(UI_FONT_ROLE_TITLE)->font);
        assert(lv_obj_get_style_text_line_space(name, 0) ==
               ui_font_get(UI_FONT_ROLE_TITLE)->line_space);
        lv_obj_t *demo = weather_label(view, lv_i18n_get(LV_I18N_APPS_DEMO));
        assert(demo && lv_obj_get_style_text_font(demo, 0) ==
               ui_font_get(UI_FONT_ROLE_CAPTION)->font);
        assert(lv_obj_get_style_text_line_space(demo, 0) ==
               ui_font_get(UI_FONT_ROLE_CAPTION)->line_space);
        assert(weather_label(view, "99 C") && weather_label(view, "Paper weather"));
    }
    /* Global teardown keeps old screen's art alive until its deletion, but
     * cancels its animation and drops all state delivery references. */
    ui_menu_host_destroy();
    assert(!lv_anim_get(sun, NULL));
    assert(pixels->data);
    ui_menu_weather_view.destroy();
    ui_menu_weather_state(&message);
    lv_obj_delete(parent);

    for (unsigned i = 0; i < 12; ++i) {
        parent = lv_obj_create(lv_screen_active());
        assert(ui_menu_host_create(parent, NULL) == ESP_OK);
        ui_menu_host_set_active(true);
        assert(ui_menu_host_push(&ui_menu_weather_view) == ESP_OK);
        message.sequence++;
        message.payload.weather.condition = i % 8;
        ui_menu_weather_state(&message);
        assert(ui_menu_host_back());
        ui_menu_weather_state(&message);
        ui_menu_host_destroy();
        lv_obj_delete(parent);
    }
    puts("PASS weather: original eight paper scenes, typed/inactive states, errors and image lifetime");
}
