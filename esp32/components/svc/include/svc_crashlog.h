#pragma once

#include <stddef.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* app_main 起始调用，读取上次异常复位的现场并初始化本次运行的 RTC 记录。 */
void svc_crashlog_begin(void);
/* NVS 初始化后调用，保存最近一次异常复位及累计记录次数。 */
void svc_crashlog_save(void);
/* 读出文本记录。length 不含结尾 NUL，尚无记录时返回 ESP_ERR_NOT_FOUND。 */
esp_err_t svc_crashlog_read(char *out, size_t capacity, size_t *length);

#ifdef __cplusplus
}
#endif
