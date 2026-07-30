/*
 * lv_i18n — minimal two-language string table for EEBadge.
 *
 * Phrases are addressed by an enum key; a [lang][key] table holds the strings.
 * `_(key)` returns the phrase in the current language. Switching the language
 * broadcasts APP_EVT_LANG_CHANGED so the UI can refresh the visible page.
 *
 * When the phrase set grows, this can be swapped for the official lv_i18n
 * (yml + python codegen) without changing the `_()` call sites.
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LV_I18N_LANG_EN = 0,
    LV_I18N_LANG_ZH,
    LV_I18N_LANG_COUNT,
} lv_i18n_lang_t;

/* Phrase keys. Keep in sync with the table in lv_i18n.c. */
typedef enum {
    LV_I18N_APP_TITLE = 0,
    LV_I18N_SETTINGS,
    LV_I18N_BACK,
    LV_I18N_BRIGHTNESS,
    LV_I18N_LANGUAGE,
    LV_I18N_COUNTER,
    LV_I18N_KEY_COUNT,
} lv_i18n_key_t;

/** Set the initial language without broadcasting (call once at init). */
void lv_i18n_init(lv_i18n_lang_t lang);

/** Switch language and broadcast APP_EVT_LANG_CHANGED. */
void lv_i18n_set_lang(lv_i18n_lang_t lang);

/** Current language. */
lv_i18n_lang_t lv_i18n_get_lang(void);

/** Look up a phrase in the current language. */
const char *lv_i18n_get(lv_i18n_key_t key);

/** Shorthand used at call sites. */
#define _(key) lv_i18n_get(key)

#ifdef __cplusplus
}
#endif
