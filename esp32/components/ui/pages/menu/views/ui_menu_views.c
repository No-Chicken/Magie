#include "ui_menu_views.h"
#include "ui_notify.h"
#include "ui_language.h"

static void back_cb(lv_event_t *e)
{
    (void)e;
    if (ui_menu_host_active()) ui_menu_host_pop();
}

static void language_cb(lv_event_t *e)
{
    (void)e;
    if (!ui_menu_host_active()) return;
    ui_language_set((lv_i18n_lang_t)((lv_i18n_get_lang() + 1) % LV_I18N_LANG_COUNT));
}

static void title(lv_obj_t *parent, lv_i18n_key_t key)
{
    lv_obj_t *label = ui_title(parent, key);
    lv_obj_align(label, LV_ALIGN_TOP_MID, 0, 78);
}

static esp_err_t settings_build(lv_obj_t *parent)
{
    title(parent, LV_I18N_SETTINGS);
    lv_obj_t *language = ui_button(parent, LV_I18N_LANGUAGE, language_cb, NULL);
    lv_obj_align(language, LV_ALIGN_CENTER, 0, -20);
    lv_obj_t *back = ui_button(parent, LV_I18N_BACK, back_cb, NULL);
    lv_obj_align(back, LV_ALIGN_CENTER, 0, 70);
    return ESP_OK;
}

static esp_err_t placeholder(lv_obj_t *parent, lv_i18n_key_t key)
{
    title(parent, key);
    lv_obj_t *button = ui_button(parent, LV_I18N_MENU_SOON, NULL, NULL);
    lv_obj_set_width(button, 240);
    lv_obj_center(button);
    lv_obj_add_state(button, LV_STATE_DISABLED);
    lv_obj_t *back = ui_button(parent, LV_I18N_BACK, back_cb, NULL);
    lv_obj_align(back, LV_ALIGN_CENTER, 0, 100);
    return ESP_OK;
}

static esp_err_t games_build(lv_obj_t *parent)
{
    return placeholder(parent, LV_I18N_MENU_GAMES);
}

static esp_err_t weather_build(lv_obj_t *parent)
{
    return placeholder(parent, LV_I18N_MENU_WEATHER);
}

const ui_menu_view_t ui_menu_settings_view = {.build = settings_build};
const ui_menu_view_t ui_menu_games_view = {.build = games_build};
const ui_menu_view_t ui_menu_weather_view = {.build = weather_build};
