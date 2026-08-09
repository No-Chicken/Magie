/*
 * ui_helpers — small factory helpers for the COMMON case (role's default
 * font/color, default layout). They are convenience wrappers, not the only
 * legal way to build a widget: when a page needs a font/size/color/layout
 * the factories don't offer, build that widget with plain LVGL calls instead
 * of fighting the factory: call ui_apply_font() for the role's font/line-space,
 * and ui_i18n_tag() to opt into ui_retranslate() if it's static localized
 * text. You can also call a
 * factory and then immediately override the returned object's style
 * (font/color/size/...) with plain lv_obj_set_style_*() — local style
 * overrides always win over whatever a factory set internally, so this does
 * not fight the tagging.
 *
 * ui_title(), ui_i18n_label() and ui_button() tag the label they create with
 * its (i18n key, font role) via ui_i18n_tag(); ui_retranslate() uses that tag
 * to refresh a whole screen's text AND font in one call (see ui_fonts.h for
 * why font, not just text, may need to change with the language), so most
 * pages' on_notify handler can react to UI_NOTIFY_LANG_CHANGED with a
 * one-liner instead of hand-listing every label. ui_label() is for text that
 * is NOT a static localized phrase (e.g.
 * contains a formatted runtime value) — it is deliberately left untagged,
 * since ui_retranslate() would overwrite whatever dynamic content it holds.
 */
#pragma once

#include "lvgl.h"
#include "lv_i18n.h"
#include "ui_fonts.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Dark screen background used by all pages. */
void ui_style_screen(lv_obj_t *screen);

/** Centered title label (UI_FONT_ROLE_TITLE). Override the returned object's
    style for a one-off custom look. Returns the label. */
lv_obj_t *ui_title(lv_obj_t *parent, lv_i18n_key_t key);

/** A text label (UI_FONT_ROLE_BODY). Returns the label. */
lv_obj_t *ui_label(lv_obj_t *parent, const char *text);

/** A static, localized text label (auto-refreshed by ui_retranslate()). */
lv_obj_t *ui_i18n_label(lv_obj_t *parent, lv_i18n_key_t key);

/** A button with a centered i18n caption and a click callback. */
lv_obj_t *ui_button(lv_obj_t *parent, lv_i18n_key_t key, lv_event_cb_t cb, void *user);

/**
 * Apply `role`'s current-language {font, line_space} (see ui_font_get()) to
 * `label`. The factories above call this internally; expose it so a
 * custom-built widget (plain lv_label_create() + lv_obj_set_style_*()) can
 * pick up a role's font/line-space without duplicating the ui_font_get()
 * lookup, including roles the factories don't have a dedicated wrapper for.
 * Pair with ui_i18n_tag() so ui_retranslate() also re-applies it on
 * language change.
 */
void ui_apply_font(lv_obj_t *label, ui_font_role_t role);

/**
 * Tag any label (however it was built/styled) with an i18n key + font role
 * so ui_retranslate() will refresh both its text and its font. Use this when
 * a widget is custom-built with plain LVGL calls instead of going through
 * ui_title()/ui_i18n_label()/ui_button().
 */
void ui_i18n_tag(lv_obj_t *label, lv_i18n_key_t key, ui_font_role_t role);

/**
 * Kill the default theme's state-transition animation on one selector.
 *
 * The theme attaches a transition to buttons (lv_theme_default.c:817-819),
 * slider knobs (:894-895) and more, animating bg color/opa and the transform
 * properties over TRANSITION_TIME on every state change. On this panel that
 * means a per-frame style animation and, in PARTIAL render mode, a full
 * band-repaint pushed over 40MHz QSPI for each of those frames.
 *
 * Do NOT "just" call lv_obj_set_style_transition(obj, NULL, selector) to get
 * rid of it: LVGL expresses "no transition" as the property being ABSENT, not
 * as a NULL value. Setting it to NULL stores NULL, and update_obj_state()
 * dereferences the value without a null check (lv_obj.c:1121 then :1125
 * reads tr->props[j]), so the first press panics with LoadProhibited on
 * address 0. This helper stores a valid descriptor whose property array is
 * just the terminator instead, so that loop exits immediately.
 *
 * @param obj       any object
 * @param selector  part | state, same form as lv_obj_set_style_*()
 */
void ui_disable_transition(lv_obj_t *obj, lv_style_selector_t selector);

/**
 * Recursively refresh every label under `root` that was tagged (by
 * ui_title()/ui_i18n_label()/ui_button() or directly via ui_i18n_tag()): its
 * text to the current language's phrase, and its font/line-space to that
 * role's variant for the current language (see ui_fonts.h). Call from a
 * page's on_notify handler, after checking `id == UI_NOTIFY_LANG_CHANGED`,
 * with lv_screen_active() as `root`.
 */
void ui_retranslate(lv_obj_t *root);

#ifdef __cplusplus
}
#endif
