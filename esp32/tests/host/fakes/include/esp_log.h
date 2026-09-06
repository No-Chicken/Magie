#pragma once

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static inline void fake_esp_log_ignore(
    const char *tag, const char *format, ...)
{
    if (getenv("EEBADGE_NAV_TRACE_CAPTURE_ONLY") == NULL ||
        tag == NULL || format == NULL || strcmp(tag, "wallpaper_nav") != 0) {
        return;
    }
    va_list arguments;
    va_start(arguments, format);
    (void)vfprintf(stdout, format, arguments);
    va_end(arguments);
    (void)fputc('\n', stdout);
}

#define ESP_LOGE(...) fake_esp_log_ignore(__VA_ARGS__)
#define ESP_LOGW(...) fake_esp_log_ignore(__VA_ARGS__)
#define ESP_LOGI(...) fake_esp_log_ignore(__VA_ARGS__)
