#include "ui_fonts.h"

/* Noto Sans Medium：统一拉丁/CJK 字体。SC 汉字与假名 + KR 韩文子集，
 * 包含所有语言的自称，因此语言选项不会随当前语言丢字。
 * 五个字号始终从同一份 strings.csv 一起生成。
 */
#ifndef UI_NO_CJK_FONT
LV_FONT_DECLARE(font_cjk_18);
LV_FONT_DECLARE(font_cjk_24);
LV_FONT_DECLARE(font_cjk_28);
LV_FONT_DECLARE(font_cjk_36);
LV_FONT_DECLARE(font_cjk_48);
#define TEXT_FONT(size) (&font_cjk_##size)
#else
#define TEXT_FONT(size) (&lv_font_montserrat_##size)
#endif

static const ui_font_variant_t s_fonts[UI_FONT_ROLE_COUNT] = {
    [UI_FONT_ROLE_TITLE] = {TEXT_FONT(36), -4},
    [UI_FONT_ROLE_BODY] = {TEXT_FONT(24), -3},
    [UI_FONT_ROLE_MENU_TITLE] = {TEXT_FONT(48), -5},
    [UI_FONT_ROLE_CAPTION] = {TEXT_FONT(18), -2},
    [UI_FONT_ROLE_MENU_ITEM] = {TEXT_FONT(28), -3},
};

const ui_font_variant_t *ui_font_get(ui_font_role_t role)
{
    return &s_fonts[role];
}
