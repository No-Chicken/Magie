#include "ui_fonts.h"
#include "src/osal/lv_os_private.h"

#if !LV_USE_FONT_COMPRESSED && !defined(UI_NO_CJK_FONT)
#error "Enable LV_USE_FONT_COMPRESSED for the bundled CJK fonts"
#endif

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

/* LVGL 9.5 的 RLE 解码器在两个软件绘制任务间共享读指针。 */
static lv_mutex_t s_decode_mutex;

void ui_fonts_init(void)
{
    lv_mutex_init(&s_decode_mutex);
}

const void *ui_font_get_compressed_bitmap(lv_font_glyph_dsc_t *glyph, lv_draw_buf_t *draw_buf)
{
    if (lv_mutex_lock(&s_decode_mutex) != LV_RESULT_OK) return NULL;
    const void *bitmap = lv_font_get_bitmap_fmt_txt(glyph, draw_buf);
    lv_mutex_unlock(&s_decode_mutex);
    return bitmap;
}
