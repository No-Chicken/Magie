#include "ui_fonts.h"
#include "lv_i18n.h"

/*
 * CJK subset fonts, one per pixel size (see root README "字体子集与 Flash
 * 占用" for the lv_font_conv invocation). Named by script + size only, not by
 * role: the font asset itself doesn't know or care which role uses it, that
 * mapping lives entirely in s_fonts below. Each contains ASCII + every
 * Han/Hiragana/Katakana glyph strings.csv actually uses.
 */
#ifndef UI_NO_CJK_FONT
extern const lv_font_t font_cjk_36;
extern const lv_font_t font_cjk_24;
extern const lv_font_t font_cjk_18;
#define UI_CJK_FONT_36 (&font_cjk_36)
#define UI_CJK_FONT_24 (&font_cjk_24)
#define UI_CJK_FONT_18 (&font_cjk_18)
#else
#define UI_CJK_FONT_36 (&lv_font_montserrat_36)
#define UI_CJK_FONT_24 (&lv_font_montserrat_24)
#define UI_CJK_FONT_18 (&lv_font_montserrat_18)
#endif

/*
 * Font assets are chosen per WRITING SYSTEM ("script"), not per language:
 * dozens of Latin-alphabet languages can share one font, and Chinese/Japanese
 * share a CJK (Han + Kana) font. Keying the font table directly by
 * lv_i18n_lang_t would make it grow one row per language even when most
 * languages need the exact same asset; keying by script keeps it small no
 * matter how many languages strings.csv gains.
 *
 * Add a script here (and a font_<script>_<size>.c per role, see root README
 * "字体子集与 Flash 占用") only when a language actually needs an asset none
 * of the existing scripts cover. Note some scripts are more than "a different
 * bitmap font": Arabic needs RTL, Hindi/Devanagari needs shaping (see root
 * README) — those aren't solved by adding a row here.
 */
typedef enum {
    UI_FONT_SCRIPT_DEFAULT = 0,  /*!< Latin-script languages, e.g. en */
    UI_FONT_SCRIPT_CJK,          /*!< Chinese + Japanese, shared Han/Kana font */
    UI_FONT_SCRIPT_COUNT,
} ui_font_script_t;

/* Every language in lv_i18n_lang_t (generated from strings.csv) must have a
   row here -- add one when strings.csv gains a language column. */
static const ui_font_script_t s_lang_script[LV_I18N_LANG_COUNT] = {
    [LV_I18N_LANG_EN] = UI_FONT_SCRIPT_DEFAULT,
    [LV_I18N_LANG_ZH] = UI_FONT_SCRIPT_CJK,
    [LV_I18N_LANG_JA] = UI_FONT_SCRIPT_CJK,
};

/*
 * Sizes (466x466 px on a 1.75" round AMOLED, ~266 ppi, worn/viewed at close
 * range like a watch face): TITLE 36 / BODY 24 / CAPTION 18. Font FAMILY is
 * still a placeholder — Montserrat (LVGL built-in) for the default/Latin
 * script, DengXian for CJK — swap either one out later without touching
 * anything outside this file. Each role's CJK line_space is a few px negative
 * vs. Latin's 0: CJK glyphs fill the full em-square and read visually taller
 * than Latin letters at the same nominal size, so tighter line spacing keeps
 * multi-line CJK text from looking looser than the equivalent English.
 *
 * Add a role here + a row below when a page actually needs a new visual size
 * (don't invent roles nobody uses yet); add a script column only when a
 * language needs an asset none of the existing scripts cover (see above).
 */
static const ui_font_variant_t s_fonts[UI_FONT_ROLE_COUNT][UI_FONT_SCRIPT_COUNT] = {
    [UI_FONT_ROLE_TITLE] = {
        [UI_FONT_SCRIPT_DEFAULT] = { .font = &lv_font_montserrat_36, .line_space = 0 },
        [UI_FONT_SCRIPT_CJK]     = { .font = UI_CJK_FONT_36,         .line_space = -4 },
    },
    [UI_FONT_ROLE_BODY] = {
        [UI_FONT_SCRIPT_DEFAULT] = { .font = &lv_font_montserrat_24, .line_space = 0 },
        [UI_FONT_SCRIPT_CJK]     = { .font = UI_CJK_FONT_24,         .line_space = -3 },
    },
    [UI_FONT_ROLE_CAPTION] = {
        [UI_FONT_SCRIPT_DEFAULT] = { .font = &lv_font_montserrat_18, .line_space = 0 },
        [UI_FONT_SCRIPT_CJK]     = { .font = UI_CJK_FONT_18,         .line_space = -2 },
    },
};

const ui_font_variant_t *ui_font_get(ui_font_role_t role)
{
    ui_font_script_t script = s_lang_script[lv_i18n_get_lang()];
    return &s_fonts[role][script];
}
