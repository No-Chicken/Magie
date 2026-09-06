#include "ui_app_visual.h"

LV_FONT_DECLARE(ui_app_font_16);
LV_FONT_DECLARE(ui_app_font_18);
LV_FONT_DECLARE(ui_app_font_20);
LV_FONT_DECLARE(ui_app_font_28);
LV_FONT_DECLARE(ui_app_font_38);
LV_FONT_DECLARE(ui_app_font_58);

const lv_font_t *ui_app_font(unsigned size)
{
    switch (size) {
    case 16: return &ui_app_font_16;
    case 18: return &ui_app_font_18;
    case 20: return &ui_app_font_20;
    case 28: return &ui_app_font_28;
    case 38: return &ui_app_font_38;
    case 58: return &ui_app_font_58;
    default: return &ui_app_font_18;
    }
}
