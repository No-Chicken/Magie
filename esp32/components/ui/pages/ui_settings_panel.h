#pragma once

#include <stdint.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

lv_obj_t *ui_settings_panel_create(lv_obj_t *content);
void ui_settings_panel_set_battery(int32_t percent);
void ui_settings_panel_reset(void);

#ifdef __cplusplus
}
#endif
