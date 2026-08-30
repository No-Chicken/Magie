/* 本文件由 components/ui/i18n/gen_i18n.py 从 strings.csv 自动生成。 */
/* 不要手改 —— 改 strings.csv 然后重新生成。 */
#include "lv_i18n.h"
#include "app_bridge.h"

static const char *s_table[LV_I18N_LANG_COUNT][LV_I18N_KEY_COUNT] = {
    [LV_I18N_LANG_EN] = {
        [LV_I18N_APP_TITLE] = "EEBadge",
        [LV_I18N_SETTINGS] = "Settings",
        [LV_I18N_BACK] = "Back",
        [LV_I18N_BRIGHTNESS] = "Brightness",
        [LV_I18N_LANGUAGE] = "Language",
        [LV_I18N_DIAGNOSTICS] = "Diagnostics",
        [LV_I18N_SELFTEST_RUNNING] = "Testing...",
        [LV_I18N_SELFTEST_RERUN] = "Run again",
        [LV_I18N_TOUCH_CHECK] = "Touch here to test",
        [LV_I18N_SLIDE_TO_POWER_OFF] = "Slide to power off",
        [LV_I18N_GIF_NONE] = "No animation stored",
        [LV_I18N_GIF_EXIT_HINT] = "Long press to exit",
    },
    [LV_I18N_LANG_ZH] = {
        [LV_I18N_APP_TITLE] = "EEBadge",
        [LV_I18N_SETTINGS] = "设置",
        [LV_I18N_BACK] = "返回",
        [LV_I18N_BRIGHTNESS] = "亮度",
        [LV_I18N_LANGUAGE] = "语言",
        [LV_I18N_DIAGNOSTICS] = "硬件检测",
        [LV_I18N_SELFTEST_RUNNING] = "检测中...",
        [LV_I18N_SELFTEST_RERUN] = "重新检测",
        [LV_I18N_TOUCH_CHECK] = "点此测试触摸",
        [LV_I18N_SLIDE_TO_POWER_OFF] = "滑动关机",
        [LV_I18N_GIF_NONE] = "未存入动画",
        [LV_I18N_GIF_EXIT_HINT] = "长按退出",
    },
    [LV_I18N_LANG_JA] = {
        [LV_I18N_APP_TITLE] = "EEBadge",
        [LV_I18N_SETTINGS] = "設定",
        [LV_I18N_BACK] = "戻る",
        [LV_I18N_BRIGHTNESS] = "明るさ",
        [LV_I18N_LANGUAGE] = "言語",
        [LV_I18N_DIAGNOSTICS] = "ハードウェア診断",
        [LV_I18N_SELFTEST_RUNNING] = "テスト中...",
        [LV_I18N_SELFTEST_RERUN] = "再テスト",
        [LV_I18N_TOUCH_CHECK] = "ここをタッチ",
        [LV_I18N_SLIDE_TO_POWER_OFF] = "スライドで電源オフ",
        [LV_I18N_GIF_NONE] = "アニメ未保存",
        [LV_I18N_GIF_EXIT_HINT] = "長押しで戻る",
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
