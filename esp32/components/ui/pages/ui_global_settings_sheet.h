#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    void (*obscured_changed)(bool obscured, void *context);
    void *context;
} ui_global_settings_sheet_callbacks_t;

bool ui_global_settings_sheet_init(
    const ui_global_settings_sheet_callbacks_t *callbacks);
bool ui_global_settings_sheet_open(void);
void ui_global_settings_sheet_close(void);
void ui_global_settings_sheet_cancel_input(void);
void ui_global_settings_sheet_deinit(void);
bool ui_global_settings_sheet_visible(void);
bool ui_global_settings_sheet_input_captured(void);
void ui_global_settings_sheet_set_modal_blocked(bool blocked);
void ui_global_settings_sheet_set_battery(int32_t percent);
lv_obj_t *ui_global_settings_sheet_sensor(void);
lv_obj_t *ui_global_settings_sheet_capture(void);

#ifdef __cplusplus
}
#endif
