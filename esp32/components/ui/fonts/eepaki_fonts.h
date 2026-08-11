#ifndef EEPAKI_FONTS_H
#define EEPAKI_FONTS_H

#include "lvgl.h"

typedef struct eepaki_font_bundle {
    const lv_font_t *size_12;
    const lv_font_t *size_16;
    const lv_font_t *size_18;
    const lv_font_t *size_20;
    const lv_font_t *size_22;
    const lv_font_t *size_28;
    const lv_font_t *size_36;
    const lv_font_t *size_38;
    const lv_font_t *size_58;
} eepaki_font_bundle_t;

LV_FONT_DECLARE(eepaki_font_12);
LV_FONT_DECLARE(eepaki_font_16);
LV_FONT_DECLARE(eepaki_font_18);
LV_FONT_DECLARE(eepaki_font_20);
LV_FONT_DECLARE(eepaki_font_22);
LV_FONT_DECLARE(eepaki_font_28);
LV_FONT_DECLARE(eepaki_font_36);
LV_FONT_DECLARE(eepaki_font_38);
LV_FONT_DECLARE(eepaki_font_58);

const eepaki_font_bundle_t *eepaki_fonts_get(void);

#endif
