#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "subapps/weather/ui_menu_weather.h"
#include "ui_notify.h"
#include "ui_helpers.h"

static lv_obj_t *weather_label(lv_obj_t *root, const char *text)
{
    if (lv_obj_check_type(root, &lv_label_class) && strcmp(lv_label_get_text(root), text) == 0) return root;
    for (uint32_t i = 0; i < lv_obj_get_child_count(root); ++i) {
        lv_obj_t *found = weather_label(lv_obj_get_child(root, i), text);
        if (found) return found;
    }
    return NULL;
}

void test_weather_visual(void (*capture)(const char *))
{
    lv_obj_t *parent = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(parent); lv_obj_set_size(parent, 466, 466);
    assert(ui_menu_host_create(parent, NULL) == ESP_OK);
    ui_menu_host_set_active(true);
    assert(ui_menu_host_push(&ui_menu_weather_view) == ESP_OK);
    lv_obj_t *host = lv_obj_get_child(parent, 0);
    lv_obj_t *view = lv_obj_get_child(host, 1);
    lv_obj_t *scene = lv_obj_get_child(view, 0);
    lv_obj_update_layout(parent);
    assert(lv_color_eq(lv_obj_get_style_bg_color(view, 0), lv_color_black()));
    lv_obj_t *title = weather_label(view, lv_i18n_get(LV_I18N_MENU_WEATHER));
    assert(title && lv_obj_get_y(title) == 60);
    assert(lv_obj_get_style_text_font(title, 0) == ui_font_get(UI_FONT_ROLE_TITLE)->font);
    assert(lv_obj_get_y(scene) == 167);

    app_ui_msg_t message = APP_UI_MSG_INITIALIZER(APP_ID_WEATHER, APP_UI_STATE_WEATHER);
    strcpy(message.payload.weather.name, "Sunny");
    strcpy(message.payload.weather.description, "Clear sky");
    strcpy(message.payload.weather.metric, "12:00");
    message.payload.weather.temperature_c = 23;
    message.payload.weather.status = APP_UI_WEATHER_STATUS_READY;
    for (unsigned i = 0; i < 8; ++i) {
        message.sequence++; message.payload.weather.condition = i;
        ui_menu_weather_state(&message); lv_obj_update_layout(parent);
        assert(lv_obj_get_child_count(scene) >= 1 && lv_obj_get_child_count(scene) <= 2);
        lv_obj_t *icon = lv_obj_get_child(scene, lv_obj_get_child_count(scene) - 1);
        assert(lv_obj_get_width(icon) == 80 && lv_obj_get_height(icon) == 80);
        assert(!lv_obj_check_type(icon, &lv_image_class));
        assert(lv_anim_get(icon, NULL));
        lv_tick_inc(181); lv_timer_handler();
        assert(lv_obj_get_child_count(scene) == 1);
        assert(!lv_anim_get(lv_obj_get_child(scene, 0), NULL));
        lv_obj_t *temperature = weather_label(view, "23°");
        assert(temperature && lv_obj_get_style_text_font(temperature, 0) == ui_font_get(UI_FONT_ROLE_MENU_TITLE)->font);
        assert(lv_obj_get_y(temperature) == 272);
        lv_obj_t *name = weather_label(view, "Sunny");
        assert(name && lv_obj_get_y(name) == 113);
        assert(lv_obj_get_style_text_font(name, 0) == ui_font_get(UI_FONT_ROLE_CAPTION)->font);
        assert(weather_label(view, "Clear sky") && weather_label(view, "12:00"));
        assert(weather_label(view, lv_i18n_get(LV_I18N_APPS_DEMO)));
        if (capture) { char path[96]; snprintf(path, sizeof(path), "build/ui_tests/weather_scene_%u.bmp", i); capture(path); }
    }

    /* Re-entry cancels the previous pair before starting the latest type. */
    message.sequence++; message.payload.weather.condition = 2;
    ui_menu_weather_state(&message);
    message.sequence++; message.payload.weather.condition = 4;
    ui_menu_weather_state(&message);
    assert(lv_obj_get_child_count(scene) >= 1 && lv_obj_get_child_count(scene) <= 2);
    lv_tick_inc(181); lv_timer_handler();
    assert(lv_obj_get_child_count(scene) == 1);

    message.sequence++; message.payload.weather.temperature_c = 99;
    ui_menu_weather_state(&message);
    assert(weather_label(view, "99°") && lv_obj_get_child_count(scene) == 1);
    assert(!lv_anim_get(lv_obj_get_child(scene, 0), NULL));

    message.payload.weather.temperature_c = 55; message.type = APP_UI_STATE_CODEX_USAGE;
    ui_menu_weather_state(&message); assert(!weather_label(view, "55°"));
    message.type = APP_UI_STATE_WEATHER; ui_menu_host_set_active(false); message.sequence++;
    ui_menu_weather_state(&message); assert(!weather_label(view, "55°"));
    ui_menu_host_set_active(true); message.sequence -= 2;
    ui_menu_weather_state(&message); assert(!weather_label(view, "55°"));

    message.sequence += 3; message.payload.weather.status = APP_UI_WEATHER_STATUS_ERROR;
    ui_menu_weather_state(&message);
    assert(lv_obj_get_child_count(scene) == 0);
    assert(weather_label(view, lv_i18n_get(LV_I18N_APPS_UNAVAILABLE)));

    message.sequence++; message.payload.weather.status = APP_UI_WEATHER_STATUS_READY;
    message.payload.weather.condition = 0; ui_menu_weather_state(&message);
    lv_obj_t *sun = lv_obj_get_child(scene, 0);
    for (unsigned lang = 0; lang < LV_I18N_LANG_COUNT; ++lang) {
        lv_i18n_init((lv_i18n_lang_t)lang); ui_menu_host_notify(UI_NOTIFY_LANG_CHANGED, NULL);
        lv_obj_t *localized_title = weather_label(view, lv_i18n_get(LV_I18N_MENU_WEATHER));
        assert(localized_title && lv_obj_get_style_text_font(localized_title, 0) == ui_font_get(UI_FONT_ROLE_TITLE)->font);
        lv_obj_t *name = weather_label(view, "Sunny");
        assert(name && lv_obj_get_style_text_font(name, 0) == ui_font_get(UI_FONT_ROLE_CAPTION)->font);
        lv_obj_t *demo = weather_label(view, lv_i18n_get(LV_I18N_APPS_DEMO));
        assert(demo && lv_obj_get_style_text_font(demo, 0) == ui_font_get(UI_FONT_ROLE_CAPTION)->font);
    }
    ui_menu_host_destroy(); assert(!lv_anim_get(sun, NULL));
    ui_menu_weather_view.destroy(); ui_menu_weather_state(&message); lv_obj_delete(parent);
    puts("PASS weather: eight native monochrome icons, bounded states and finite transitions");
}
