#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

LV_FONT_DECLARE(font_app_titles_28);

typedef enum {
    UI_FONT_ROLE_TITLE = 0,   
    UI_FONT_ROLE_BODY,
    UI_FONT_ROLE_MENU_TITLE,
    UI_FONT_ROLE_CAPTION,        
    UI_FONT_ROLE_MENU_ITEM,
    UI_FONT_ROLE_COUNT,
} ui_font_role_t;

typedef struct {
    const lv_font_t *font;
    int16_t line_space;   /*!< extra inter-line spacing; 0 = font/LVGL default */
} ui_font_variant_t;

/** 按「当前」语言查出 `role` 对应的 {字体, 行距}。 */
const ui_font_variant_t *ui_font_get(ui_font_role_t role);

void ui_fonts_init(void);
const void *ui_font_get_compressed_bitmap(lv_font_glyph_dsc_t *glyph, lv_draw_buf_t *draw_buf);

#ifdef __cplusplus
}
#endif
