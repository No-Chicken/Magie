#include "lv_i18n.h"
#include "app_events.h"

/* [lang][key] phrase table. The Chinese strings define which glyphs the font
   subset must contain — keep fonts/README in sync when editing these. */
static const char *s_table[LV_I18N_LANG_COUNT][LV_I18N_KEY_COUNT] = {
    [LV_I18N_LANG_EN] = {
        [LV_I18N_APP_TITLE]  = "EEBadge",
        [LV_I18N_SETTINGS]   = "Settings",
        [LV_I18N_BACK]       = "Back",
        [LV_I18N_BRIGHTNESS] = "Brightness",
        [LV_I18N_LANGUAGE]   = "Language",
        [LV_I18N_COUNTER]    = "Counter",
    },
    [LV_I18N_LANG_ZH] = {
        [LV_I18N_APP_TITLE]  = "EEBadge",
        [LV_I18N_SETTINGS]   = "设置",
        [LV_I18N_BACK]       = "返回",
        [LV_I18N_BRIGHTNESS] = "亮度",
        [LV_I18N_LANGUAGE]   = "语言",
        [LV_I18N_COUNTER]    = "计数",
    },
};

static lv_i18n_lang_t s_lang = LV_I18N_LANG_EN;

void lv_i18n_init(lv_i18n_lang_t lang)
{
    s_lang = (lang < LV_I18N_LANG_COUNT) ? lang : LV_I18N_LANG_EN;
}

void lv_i18n_set_lang(lv_i18n_lang_t lang)
{
    if (lang >= LV_I18N_LANG_COUNT || lang == s_lang) {
        return;
    }
    s_lang = lang;
    app_event_post(APP_EVT_LANG_CHANGED, &s_lang, sizeof(s_lang));
}

lv_i18n_lang_t lv_i18n_get_lang(void)
{
    return s_lang;
}

const char *lv_i18n_get(lv_i18n_key_t key)
{
    if (key >= LV_I18N_KEY_COUNT) {
        return "";
    }
    const char *s = s_table[s_lang][key];
    return s ? s : "";
}
