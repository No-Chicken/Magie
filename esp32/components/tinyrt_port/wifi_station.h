#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

/* 固定长度缓冲在配置时补零，支持恰好 32 字节的 SSID 和 64 字节 PSK。 */
typedef struct {
    uint8_t ssid[32];
    uint8_t password[64];
} tinyrt_station_profile_t;

esp_err_t tinyrt_station_start(const tinyrt_station_profile_t *profile);
void tinyrt_station_stop(void);
bool tinyrt_station_online(void);
bool tinyrt_station_has_ip(void);
