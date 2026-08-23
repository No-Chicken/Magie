/*
 * RTC：PCF8563，挂共用 I2C 总线，靠板上的备用电源在主电掉了之后继续走时。
 *
 * INT 引脚在原理图上没接出来，所以闹钟/唤醒功能不做 —— 做了也没有出口。
 */
#pragma once

#include <stdbool.h>
#include <time.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 拉起 RTC，如果它里面的时间可信就采纳它。
 *
 * 「可信」的意思是：自上次有人写过它之后，芯片没有掉过电。掉过电时系统时钟不动，
 * 这次调用仍然返回 ESP_OK —— 时钟没设过是一块新板子的正常状态，不是故障。
 * 要区分这两种情况，用 bsp_rtc_is_valid()。
 *
 * 成功之后标准的 time() / localtime() 就能直接用，不需要再碰 BSP，因为 RTC 的值
 * 在这里就被推进系统时钟了。
 */
esp_err_t bsp_rtc_init(void);

/** @brief 直接读 RTC，绕过系统时钟。 */
esp_err_t bsp_rtc_get_time(struct tm *out);

/**
 * @brief 同时设置 RTC 和系统时钟。
 *
 * 同时把存下的时间标记为可信。芯片的「两位年份 + 世纪位」编码只装得下
 * 2000..2099 年，超出就是 ESP_ERR_INVALID_ARG。
 */
esp_err_t bsp_rtc_set_time(const struct tm *in);

/** @brief RTC 自上次被设置以来掉过电则为 false。 */
esp_err_t bsp_rtc_is_valid(bool *valid);

#ifdef __cplusplus
}
#endif
