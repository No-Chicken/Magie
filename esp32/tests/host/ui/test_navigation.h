#pragma once
#include "lv_lib_pm.h"

/* NONE does not retire the old screen. Tests own this synchronous teardown. */
static inline esp_err_t test_goto_without_animation(const char *name)
{
    if (lv_display_get_screen_loading(NULL)) return ESP_ERR_INVALID_STATE;
    lv_obj_t *old = lv_screen_active();
    esp_err_t result = lv_lib_pm_goto_dir(name, LV_LIB_PM_DIR_NONE);
    if (result == ESP_OK && old && old != lv_screen_active()) lv_obj_delete(old);
    return result;
}
