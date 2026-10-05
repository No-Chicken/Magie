#pragma once
#include <stdbool.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
/* 初始化动态调频，活动模式持有性能锁；不改变屏幕或输入的供电。 */
esp_err_t bsp_power_management_init(void);
esp_err_t bsp_power_low_power_set(bool enabled);
#ifdef __cplusplus
}
#endif
