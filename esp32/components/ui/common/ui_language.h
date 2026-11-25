#pragma once
#include "lv_i18n.h"
#include "esp_err.h"

/* UI 枚举与服务稳定码的唯一映射；不修改构建生成的 lv_i18n.c。 */
void ui_language_init(void);
esp_err_t ui_language_set(lv_i18n_lang_t language);
/* 包内标题顺序为 zh、ja、ko。缺译或英文界面使用包头标题。 */
const char *ui_language_app_title(const char *title, const char localized[3][64]);
