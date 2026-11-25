#include "ui_language.h"
#include "svc_settings.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "ui_language";
static const struct { lv_i18n_lang_t language; const char *code; } s_languages[] = {
    {LV_I18N_LANG_EN, "en"}, {LV_I18N_LANG_ZH, "zh"}, {LV_I18N_LANG_JA, "ja"},
    {LV_I18N_LANG_KO, "ko"},
};

void ui_language_init(void)
{
    const char *code = svc_settings_language_get();
    for (unsigned i = 0; i < sizeof(s_languages) / sizeof(s_languages[0]); ++i) {
        if (code && strcmp(code, s_languages[i].code) == 0) {
            lv_i18n_init(s_languages[i].language);
            return;
        }
    }
    lv_i18n_init(LV_I18N_LANG_EN);
}

esp_err_t ui_language_set(lv_i18n_lang_t language)
{
    for (unsigned i = 0; i < sizeof(s_languages) / sizeof(s_languages[0]); ++i) {
        if (language != s_languages[i].language) continue;
        esp_err_t err = svc_settings_language_set(s_languages[i].code);
        if (err == ESP_OK) lv_i18n_set_lang(language);
        else ESP_LOGW(TAG, "language unchanged: %s", esp_err_to_name(err));
        return err;
    }
    return ESP_ERR_INVALID_ARG;
}

const char *ui_language_app_title(const char *title, const char localized[3][64])
{
    const char *selected;
    switch (lv_i18n_get_lang()) {
        case LV_I18N_LANG_ZH: selected = localized[0]; break;
        case LV_I18N_LANG_JA: selected = localized[1]; break;
        case LV_I18N_LANG_KO: selected = localized[2]; break;
        default: return title;
    }
    return selected[0] ? selected : title;
}
