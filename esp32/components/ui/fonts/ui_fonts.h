/* Central, locked font bundle for the English device UI. */
#pragma once

#include "eepaki_fonts.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UI_FONT_12 (&eepaki_font_12)
#define UI_FONT_16 (&eepaki_font_16)
#define UI_FONT_18 (&eepaki_font_18)
#define UI_FONT_20 (&eepaki_font_20)
#define UI_FONT_22 (&eepaki_font_22)
#define UI_FONT_28 (&eepaki_font_28)
#define UI_FONT_36 (&eepaki_font_36)
#define UI_FONT_38 (&eepaki_font_38)
#define UI_FONT_58 (&eepaki_font_58)
#define UI_FONT_DEFAULT UI_FONT_20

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
