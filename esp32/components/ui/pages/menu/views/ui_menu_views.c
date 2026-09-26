#include "ui_menu_views.h"

static void back_cb(lv_event_t *e)
{
    (void)e;
    if (ui_menu_host_active()) ui_menu_host_pop();
}

static void title(lv_obj_t *parent, lv_i18n_key_t key)
{
    lv_obj_t *label = ui_title(parent, key);
    lv_obj_align(label, LV_ALIGN_TOP_MID, 0, 78);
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

static esp_err_t settings_build(lv_obj_t *parent)
{
    return placeholder(parent, LV_I18N_SETTINGS);
}

static esp_err_t games_build(lv_obj_t *parent)
{
    return placeholder(parent, LV_I18N_MENU_GAMES);
}

const ui_menu_view_t ui_menu_settings_view = {.build = settings_build};
const ui_menu_view_t ui_menu_games_view = {.build = games_build};
