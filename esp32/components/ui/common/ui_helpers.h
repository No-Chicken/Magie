/*
 * ui_helpers — small factory helpers so pages stay declarative.
 * All text widgets use the shared default font (ASCII + CJK subset).
 */
#pragma once

#include "lvgl.h"
#include "lv_i18n.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Dark screen background used by all pages. */
void ui_style_screen(lv_obj_t *screen);

/** Centered title label (uses the default font). Returns the label. */
lv_obj_t *ui_title(lv_obj_t *parent, lv_i18n_key_t key);

/** A text label with the default font. Returns the label. */
lv_obj_t *ui_label(lv_obj_t *parent, const char *text);

/** A button with a centered i18n caption and a click callback. */
lv_obj_t *ui_button(lv_obj_t *parent, lv_i18n_key_t key, lv_event_cb_t cb, void *user);

#ifdef __cplusplus
}
#endif
