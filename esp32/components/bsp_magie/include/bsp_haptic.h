#pragma once
#include <stdint.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
/* 无马达板返回 NOT_SUPPORTED；初始化不产生震动。 */
esp_err_t bsp_haptic_init(void);
/* 1..100% 占空比，1..2000 ms；新脉冲替换旧脉冲。 */
esp_err_t bsp_haptic_pulse(uint8_t strength, uint32_t duration_ms);
/* 1..32 alternating on/off durations in ms, 60% duty for on steps. */
esp_err_t bsp_haptic_pattern(const uint16_t *steps,uint32_t n);
esp_err_t bsp_haptic_stop(void);
#ifdef __cplusplus
}
#endif
