#pragma once

static inline void fake_esp_log_ignore(
    const char *tag, const char *format, ...)
{
    (void)tag;
    (void)format;
}

#define ESP_LOGE(...) fake_esp_log_ignore(__VA_ARGS__)
#define ESP_LOGW(...) fake_esp_log_ignore(__VA_ARGS__)
#define ESP_LOGI(...) fake_esp_log_ignore(__VA_ARGS__)
