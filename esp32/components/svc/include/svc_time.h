/*
 * svc_time —— 本地时间的唯一入口。
 *
 * 存在的理由是时区。BSP 里的 PCF8563 存的是 UTC（见 bsp_rtc.c 顶部：存本地时间
 * 会让每次夏令时切换都变成正确性问题，而挂坠没有规则表），但 UI 要显示的是
 * 墙上时钟。「用哪个时区」是业务策略，不是硬件属性，所以转换放在这一层，
 * 而不是让每个页面自己 setenv("TZ") 或者自己加 8 小时。
 *
 * 因此本模块的 get/set 都收发**本地时间**，UTC 只存在于这个文件和 BSP 之间。
 * 调用方（UI 页面）不需要知道 UTC 的存在。
 *
 * 初始化由 svc_init() 负责，不需要单独调。
 */
#pragma once

#include <stdbool.h>
#include <time.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 设时区、拉起 RTC、必要时播种。幂等。
 *
 * 由 svc_init() 调用，**应用代码不要直接调**——列在这里只是因为 svc 还没有
 * 内部头文件。多调一次是无害的。
 */
esp_err_t svc_time_init(void);

/**
 * @brief 读当前本地时间。
 *
 * 读的是系统时钟（RTC 的值在 svc_init() 时已经灌进去了），不走 I2C，
 * 可以在页面 build() 或 lv_timer 里随便调，开销就是一次 localtime_r()。
 *
 * @param[out] out 填入本地时间
 * @return ESP_OK；@p out 为 NULL 时 ESP_ERR_INVALID_ARG。
 *         注意时间不可信时（RTC 掉过电且播种失败）也返回 ESP_OK ——
 *         系统时钟总有个值，要区分可信与否用 svc_time_is_valid()。
 */
esp_err_t svc_time_get(struct tm *out);

/**
 * @brief 设本地时间：同时写 RTC 和系统时钟，并标记时间为可信。
 *
 * 入参当作本地时间解释，内部转成 UTC 再交给 RTC。tm_wday / tm_yday /
 * tm_isdst 不用填，内部会归一化。
 *
 * 芯片的编码只放得下 2000..2099 年，超出范围返回 ESP_ERR_INVALID_ARG。
 *
 * @return ESP_OK；没有 RTC 的板型返回 ESP_ERR_NOT_SUPPORTED。
 */
esp_err_t svc_time_set(const struct tm *in);

/**
 * @brief 时间是否可信。
 *
 * false 表示 RTC 掉过电、当前时间是播种值或默认值，不是用户设过的真实时间。
 * 页面可以据此显示「请设置时间」而不是把一个假时间当真的显示出来。
 */
bool svc_time_is_valid(void);
int svc_time_utc_offset_minutes(void);

#ifdef __cplusplus
}
#endif
