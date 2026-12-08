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
/* 不连 AP 的站点：只开射频，固定信道与给定 MAC，供 ESP-NOW 直连使用。 */
esp_err_t tinyrt_station_start_idle(uint8_t channel, const uint8_t mac[6]);
void tinyrt_station_stop(void);
bool tinyrt_station_online(void);
bool tinyrt_station_has_ip(void);
