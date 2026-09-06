#pragma once
#include "lvgl.h"

/* Private immutable resource, expanded once by the UI owner before any App
 * labels exist. Drawing uses LVGL's original plain bitmap path on both units. */
typedef struct {
    lv_font_fmt_txt_dsc_t *descriptor;
    const uint8_t *packed;
    uint32_t packed_size;
    uint32_t pixel_size;
} ui_app_font_resource_t;
