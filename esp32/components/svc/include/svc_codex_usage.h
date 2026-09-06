/* 额度固定样本演示，不读取真实账户。 */
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SVC_CODEX_USAGE_READY,
    SVC_CODEX_USAGE_PARTIAL,
    SVC_CODEX_USAGE_LOGIN_REQUIRED,
    SVC_CODEX_USAGE_UNAVAILABLE,
} svc_codex_usage_availability_t;

typedef struct {
    uint8_t session_percent;
    uint8_t weekly_percent;
    uint32_t today_tokens;
    const char *plan; /* 服务持有的静态演示字符串，调用方不释放。 */
    bool has_today;
    svc_codex_usage_availability_t availability;
} svc_codex_usage_status_t;

/* 首次调用即可读取；刷新循环切换 RAM 内固定样本。 */
esp_err_t svc_codex_usage_status_get(svc_codex_usage_status_t *out);
esp_err_t svc_codex_usage_refresh(void);

#ifdef __cplusplus
}
#endif
