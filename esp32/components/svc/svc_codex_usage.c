#include "svc_codex_usage.h"

#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"

/* 明确的固定样本，不代表真实额度或账户状态。 */
static const svc_codex_usage_status_t s_samples[] = {
    {72, 45, 128400, "Offline Demo", true, SVC_CODEX_USAGE_READY},
    {38, 61, 0, "Offline Demo", false, SVC_CODEX_USAGE_PARTIAL},
    {91, 23, 56200, "Offline Demo", true, SVC_CODEX_USAGE_READY},
    {0, 0, 0, "Offline Demo", false, SVC_CODEX_USAGE_UNAVAILABLE},
    {0, 0, 0, "Offline Demo", false, SVC_CODEX_USAGE_LOGIN_REQUIRED},
};
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static unsigned s_sample_index;

esp_err_t svc_codex_usage_status_get(svc_codex_usage_status_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    portENTER_CRITICAL(&s_lock);
    *out = s_samples[s_sample_index];
    portEXIT_CRITICAL(&s_lock);
    return ESP_OK;
}

esp_err_t svc_codex_usage_refresh(void)
{
    portENTER_CRITICAL(&s_lock);
    s_sample_index = (s_sample_index + 1) % (sizeof(s_samples) / sizeof(s_samples[0]));
    portEXIT_CRITICAL(&s_lock);
    return ESP_OK;
}
