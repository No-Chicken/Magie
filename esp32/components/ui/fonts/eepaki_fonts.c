#include "eepaki_fonts.h"

const eepaki_font_bundle_t *eepaki_fonts_get(void)
{
    static const eepaki_font_bundle_t bundle = {
        .size_12 = &eepaki_font_12,
        .size_16 = &eepaki_font_16,
        .size_18 = &eepaki_font_18,
        .size_20 = &eepaki_font_20,
        .size_22 = &eepaki_font_22,
        .size_28 = &eepaki_font_28,
        .size_36 = &eepaki_font_36,
        .size_38 = &eepaki_font_38,
        .size_58 = &eepaki_font_58,
    };
    return &bundle;
}
