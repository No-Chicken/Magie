#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

/* 固件升级页的 USB 命令：ssid长度、密码长度、ssid、密码；空包清除。 */
esp_err_t svc_wifi_store(const uint8_t *profile, size_t length);
/* 配置存在时按需开启 STA；成功的调用各自负责 release。 */
bool svc_wifi_configured(void);
esp_err_t svc_wifi_acquire(void);
void svc_wifi_release(void);
esp_err_t svc_wifi_ipv4(char *out, size_t capacity);
