#pragma once
#include "app_font.h"
#include "lvgl.h"

typedef struct {
    lv_font_t custom;
    const uint8_t *codepoints, *glyphs, *bitmap;
    uint32_t count, bitmap_offset, bitmap_size;
} ui_app_font_face_t;

typedef struct {
    ui_app_font_face_t faces[4];
} ui_app_fonts_t;

void ui_app_fonts_init(ui_app_fonts_t *fonts, const app_font_t *data);
const lv_font_t *ui_app_fonts_get(const ui_app_fonts_t *fonts, uint32_t px);
const lv_font_t *ui_app_fonts_custom(const ui_app_fonts_t *fonts, uint32_t px);
int32_t ui_app_font_measure(const app_font_t *font, const char *text,
    uint32_t length, uint32_t px, uint32_t max_w, int32_t out[3]);
