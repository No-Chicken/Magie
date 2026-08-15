#include "svc_power.h"
#include "svc_settings.h"
#include "ui_helpers.h"

const lv_font_t font_icon_32 = {.line_height = 32U};
const lv_font_t font_icon_28 = {.line_height = 28U};

int svc_settings_brightness_get(void) { return 50; }
esp_err_t svc_settings_brightness_set(int percent)
{
    (void)percent;
    return ESP_OK;
}

int svc_settings_volume_get(void) { return 50; }
esp_err_t svc_settings_volume_set(int percent)
{
    (void)percent;
    return ESP_OK;
}

void svc_power_off(void) {}

void ui_disable_transition(lv_obj_t *object, lv_style_selector_t selector)
{
    (void)object;
    (void)selector;
}

void ui_apply_font(lv_obj_t *object, ui_font_role_t role)
{
    (void)object;
    (void)role;
}
