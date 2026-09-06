#pragma once
#include "lvgl.h"
/* UI-owner only, before mounting an App. Atomic publication; retryable on OOM.
 * Immutable pixels stay pinned through outgoing screens and subsequent Apps. */
bool ui_app_fonts_init(void);
const lv_font_t *ui_app_font(unsigned size);
