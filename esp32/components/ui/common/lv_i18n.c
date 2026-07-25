#include "lv_i18n.h"
#include "app_events.h"

/* [lang][key] phrase table. The Chinese strings define which glyphs the font
   subset must contain — keep fonts/README in sync when editing these. */
static const char *s_table[LANG_COUNT][I18N_KEY_COUNT] = {
    [LANG_EN] = {
        [I18N_APP_TITLE]  = "EEBadge",
        [I18N_SETTINGS]   = "Settings",
        [I18N_BACK]       = "Back",
        [I18N_BRIGHTNESS] = "Brightness",
        [I18N_LANGUAGE]   = "Language",
        [I18N_COUNTER]    = "Counter",
    },
    [LANG_ZH] = {
        [I18N_APP_TITLE]  = "EEBadge",
        [I18N_SETTINGS]   = "设置",
        [I18N_BACK]       = "返回",
        [I18N_BRIGHTNESS] = "亮度",
        [I18N_LANGUAGE]   = "语言",
        [I18N_COUNTER]    = "计数",
    },
};

static i18n_lang_t s_lang = LANG_EN;

void i18n_init(i18n_lang_t lang)
{
    s_lang = (lang < LANG_COUNT) ? lang : LANG_EN;
}

void i18n_set_lang(i18n_lang_t lang)
{
    if (lang >= LANG_COUNT || lang == s_lang) {
        return;
    }
    s_lang = lang;
    app_event_post(APP_EVT_LANG_CHANGED, &s_lang, sizeof(s_lang));
}

i18n_lang_t i18n_get_lang(void)
{
    return s_lang;
}

const char *i18n_get(i18n_key_t key)
{
    if (key >= I18N_KEY_COUNT) {
        return "";
    }
    const char *s = s_table[s_lang][key];
    return s ? s : "";
}
