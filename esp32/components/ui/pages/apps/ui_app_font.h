#pragma once
#include "app_font.h"
#include "lvgl.h"

/* One packaged face: a (family, px) pair with its own code points. */
typedef struct {
    lv_font_t custom;
    const uint8_t *codepoints, *glyphs, *bitmap;
    uint32_t count, bitmap_offset, bitmap_size;
    uint16_t family, px;
} ui_app_font_face_t;

typedef struct {
    ui_app_font_face_t faces[16];
    uint32_t count;
} ui_app_fonts_t;

/* Hall and confirmation pages draw app names with this packaged face. */
#define UI_APP_TITLE_FAMILY 0u
#define UI_APP_TITLE_PX 28u

void ui_app_fonts_init(ui_app_fonts_t *fonts, const app_font_t *data);
/* font is TR_FONT(family, px); bare 18/24/36/48 are family 0. Returns the exact
 * packaged face, or the system font nearest to px when the package lacks it. */
const lv_font_t *ui_app_fonts_get(const ui_app_fonts_t *fonts, uint32_t font);
/* Exact packaged face only; NULL when absent. */
const lv_font_t *ui_app_fonts_find(const ui_app_fonts_t *fonts, uint32_t family, uint32_t px);
int32_t ui_app_font_measure(const app_font_t *font, const char *text,
    uint32_t length, uint32_t font_px, uint32_t max_w, int32_t out[3]);
