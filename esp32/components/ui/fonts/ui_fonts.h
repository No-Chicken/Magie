#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    UI_FONT_ROLE_TITLE = 0,   
    UI_FONT_ROLE_BODY,
    UI_FONT_ROLE_CAPTION,        
    UI_FONT_ROLE_COUNT,
} ui_font_role_t;

typedef struct {
    const lv_font_t *font;
    int16_t line_space;   /*!< extra inter-line spacing; 0 = font/LVGL default */
} ui_font_variant_t;

/** Look up the {font, line_space} for `role` in the CURRENT language. */
const ui_font_variant_t *ui_font_get(ui_font_role_t role);

#ifdef __cplusplus
}
#endif
