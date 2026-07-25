/*
 * Central font selection for the UI.
 *
 * font_cjk_20 is a subset font generated with lv_font_conv (see fonts/README).
 * It contains ASCII + the exact Chinese glyphs used by the i18n table, so the
 * UI can render both languages. If the subset has not been generated yet,
 * define UI_NO_CJK_FONT (e.g. -DUI_NO_CJK_FONT) to fall back to the built-in
 * Montserrat font — English will render, Chinese will show as boxes.
 */
#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef UI_NO_CJK_FONT
extern const lv_font_t font_cjk_20;
#define UI_FONT_DEFAULT (&font_cjk_20)
#else
#define UI_FONT_DEFAULT (&lv_font_montserrat_20)
#endif

#ifdef __cplusplus
}
#endif
