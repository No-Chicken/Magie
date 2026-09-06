/* 天气随机演示数据，不联网。 */
#pragma once

#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t condition; /* 演示天气编号 0..7。 */
    int16_t temperature_c;
    uint8_t humidity_percent;
} svc_weather_status_t;

esp_err_t svc_weather_sample(svc_weather_status_t *out);

#ifdef __cplusplus
}
#endif
