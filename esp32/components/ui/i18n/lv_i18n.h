/* 本文件由 components/ui/i18n/gen_i18n.py 从 strings.csv 自动生成。 */
/* 不要手改 —— 改 strings.csv 然后重新生成。 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LV_I18N_LANG_EN,
    LV_I18N_LANG_ZH,
    LV_I18N_LANG_JA,
    LV_I18N_LANG_COUNT,
} lv_i18n_lang_t;

/* 词条 key，和 strings.csv 的行一一对应生成。 */
typedef enum {
    LV_I18N_APP_TITLE,
    LV_I18N_SETTINGS,
    LV_I18N_BACK,
    LV_I18N_BRIGHTNESS,
    LV_I18N_LANGUAGE,
    LV_I18N_DIAGNOSTICS,
    LV_I18N_SELFTEST_RUNNING,
    LV_I18N_SELFTEST_RERUN,
    LV_I18N_TOUCH_CHECK,
    LV_I18N_SLIDE_TO_POWER_OFF,
    LV_I18N_GIF_NONE,
    LV_I18N_GIF_EXIT_HINT,
    LV_I18N_KEY_COUNT,
} lv_i18n_key_t;

/** 设置初始语言，不广播（初始化时调用一次）。 */
void lv_i18n_init(lv_i18n_lang_t lang);

/** 切换语言并广播 APP_EVT_LANG_CHANGED。 */
void lv_i18n_set_lang(lv_i18n_lang_t lang);

/** 当前语言。 */
lv_i18n_lang_t lv_i18n_get_lang(void);

/** 按当前语言查一个词条。 */
const char *lv_i18n_get(lv_i18n_key_t key);

/** 调用点上的简写。 */
#define _(key) lv_i18n_get(key)

#ifdef __cplusplus
}
#endif
