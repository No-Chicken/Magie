#include <assert.h>
#include <string.h>

#include "svc_settings.h"
#include "ui_helpers.h"
#include "ui_page_settings.h"

static lv_obj_t *s_back_button;
static const char *s_destination;
static lv_i18n_lang_t s_language;
static esp_err_t s_goto_result;

void ui_style_screen(lv_obj_t *screen) { assert(screen != NULL); }

lv_obj_t *ui_title(lv_obj_t *parent, lv_i18n_key_t key)
{
    (void)key;
    return lv_label_create(parent);
}

lv_obj_t *ui_i18n_label(lv_obj_t *parent, lv_i18n_key_t key)
{
    (void)key;
    return lv_label_create(parent);
}

lv_obj_t *ui_button(
    lv_obj_t *parent, lv_i18n_key_t key,
    lv_event_cb_t callback, void *user_data)
{
    lv_obj_t *button = lv_button_create(parent);
    assert(button != NULL);
    lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, user_data);
    if (key == LV_I18N_BACK) {
        s_back_button = button;
    }
    return button;
}

void ui_retranslate(lv_obj_t *root) { assert(root != NULL); }

lv_i18n_lang_t lv_i18n_get_lang(void) { return s_language; }
void lv_i18n_set_lang(lv_i18n_lang_t language) { s_language = language; }

int svc_settings_brightness_get(void) { return 50; }
esp_err_t svc_settings_brightness_set(int percent)
{
    (void)percent;
    return ESP_OK;
}

esp_err_t lv_lib_pm_goto(const char *name)
{
    s_destination = name;
    return s_goto_result;
}

static void build_and_press_back(void)
{
    fake_lvgl_reset();
    s_back_button = NULL;
    s_destination = NULL;
    s_language = LV_I18N_LANG_EN;
    lv_obj_t *screen = lv_obj_create(NULL);
    assert(screen != NULL);
    ui_page_settings.build(screen);
    assert(s_back_button != NULL);
    assert(lv_obj_send_event(
               s_back_button, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_destination != NULL);
    assert(strcmp(s_destination, "wallpaper") == 0);
}

int main(void)
{
    s_goto_result = ESP_OK;
    build_and_press_back();
    s_goto_result = ESP_ERR_NOT_FOUND;
    build_and_press_back();
    return 0;
}
