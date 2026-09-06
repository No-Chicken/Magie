#include "svc_weather.h"

#include "esp_random.h"

esp_err_t svc_weather_sample(svc_weather_status_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    /* 只生成范围内的演示值；不访问网络，也不持有跨调用状态。 */
    *out = (svc_weather_status_t) {
        .condition = (uint8_t)(esp_random() % 8),
        .temperature_c = (int16_t)(esp_random() % 41) - 5,
        .humidity_percent = (uint8_t)(30 + esp_random() % 61),
    };
    return ESP_OK;
}
