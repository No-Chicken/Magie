/*
 * BSP 的 RTC 部分：PCF8563，底层用本地的 components/pcf8563 驱动。
 *
 * 芯片里存的一律当作 UTC，所以由它喂出去的系统时钟也是 UTC，标准那套时区机制
 * （setenv("TZ", ...) + tzset()）可以原样叠在上面用。改存本地时间的话，对一个根本没法
 * 知道夏令时规则的胸牌来说，每一次夏令时切换都会变成正确性问题。
 *
 * 不支持闹钟：PCF8563 的 INT 引脚在这块板子上没有连线，闹钟唤不醒任何东西。
 */
#include <stdint.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "sdkconfig.h"

#include "esp_check.h"
#include "esp_log.h"

#include "bsp_rtc.h"
#include "bsp_private.h"
#include "boards/board_select.h"

#if BOARD_HAS_RTC_PCF8563
#include "pcf8563.h"
#endif

static const char *TAG = "bsp_rtc";

#if BOARD_HAS_RTC_PCF8563

static pcf8563_handle_t s_rtc = NULL;

static bool is_leap_year(int year)
{
    return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
}

/* newlib 没有声明 timegm()；这里对 PCF8563 支持的 UTC 年份做确定性换算，
 * 避免临时修改进程级 TZ 后再调用 mktime()。 */
static bool utc_to_epoch(const struct tm *utc, time_t *out)
{
    static const uint8_t days_per_month[] = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31,
    };
    const int year = utc->tm_year + 1900;
    const int month = utc->tm_mon;
    if (year < 1970 || year > 2099 || month < 0 || month > 11 ||
        utc->tm_hour < 0 || utc->tm_hour > 23 ||
        utc->tm_min < 0 || utc->tm_min > 59 ||
        utc->tm_sec < 0 || utc->tm_sec > 59) {
        return false;
    }

    int month_days = days_per_month[month];
    if (month == 1 && is_leap_year(year)) {
        month_days++;
    }
    if (utc->tm_mday < 1 || utc->tm_mday > month_days) {
        return false;
    }

    int64_t days = 0;
    for (int current_year = 1970; current_year < year; current_year++) {
        days += is_leap_year(current_year) ? 366 : 365;
    }
    for (int current_month = 0; current_month < month; current_month++) {
        days += days_per_month[current_month];
        if (current_month == 1 && is_leap_year(year)) {
            days++;
        }
    }
    days += utc->tm_mday - 1;

    const int64_t seconds = (((days * 24) + utc->tm_hour) * 60 + utc->tm_min) * 60 + utc->tm_sec;
    const time_t epoch = (time_t)seconds;
    if ((int64_t)epoch != seconds) {
        return false;
    }
    *out = epoch;
    return true;
}

/* 把一个 struct tm（UTC）推进系统时钟。 */
static esp_err_t adopt_into_system_clock(const struct tm *utc)
{
    time_t epoch = 0;
    if (!utc_to_epoch(utc, &epoch)) {
        return ESP_ERR_INVALID_ARG;
    }
    const struct timeval tv = { .tv_sec = epoch, .tv_usec = 0 };
    return settimeofday(&tv, NULL) == 0 ? ESP_OK : ESP_FAIL;
}

esp_err_t bsp_rtc_init(void)
{
    if (s_rtc) {
        return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(bsp_priv_i2c_init(), TAG, "i2c init failed");
    ESP_RETURN_ON_ERROR(pcf8563_create(bsp_priv_i2c_bus(), BOARD_I2C_ADDR_RTC,
                                       BOARD_I2C_CLK_SPEED_HZ, &s_rtc),
                        TAG, "pcf8563 attach failed");

    bool valid = false;
    esp_err_t err = pcf8563_is_valid(s_rtc, &valid);
    if (err != ESP_OK) {
        /* attach 过程根本不碰总线，所以这是第一次真正的事务 —— 这里失败就意味着器件
           不应答。 */
        pcf8563_delete(s_rtc);
        s_rtc = NULL;
        ESP_RETURN_ON_ERROR(err, TAG, "rtc not responding at 0x%02X", BOARD_I2C_ADDR_RTC);
    }

    if (!valid) {
        /* 对一块备用电芯从来没被充过的板子来说这是正常的。别动系统时钟，让调用方自己
           决定要怎么处理。 */
        ESP_LOGW(TAG, "RTC lost power; system clock left unset");
        return ESP_OK;
    }

    struct tm now;
    ESP_RETURN_ON_ERROR(pcf8563_get_time(s_rtc, &now), TAG, "read time failed");
    ESP_RETURN_ON_ERROR(adopt_into_system_clock(&now), TAG, "adopting RTC time failed");
    ESP_LOGI(TAG, "system clock set from RTC: %04d-%02d-%02d %02d:%02d:%02d UTC",
             now.tm_year + 1900, now.tm_mon + 1, now.tm_mday,
             now.tm_hour, now.tm_min, now.tm_sec);
    return ESP_OK;
}

esp_err_t bsp_rtc_get_time(struct tm *out)
{
    ESP_RETURN_ON_FALSE(out, ESP_ERR_INVALID_ARG, TAG, "null out");
    ESP_RETURN_ON_FALSE(s_rtc, ESP_ERR_INVALID_STATE, TAG, "rtc not initialized");
    return pcf8563_get_time(s_rtc, out);
}

esp_err_t bsp_rtc_set_time(const struct tm *in)
{
    ESP_RETURN_ON_FALSE(in, ESP_ERR_INVALID_ARG, TAG, "null in");
    ESP_RETURN_ON_FALSE(s_rtc, ESP_ERR_INVALID_STATE, TAG, "rtc not initialized");

    /* 先写 RTC：如果它拒收这个值，那就没必要去动系统时钟，两边也因此保持一致。 */
    ESP_RETURN_ON_ERROR(pcf8563_set_time(s_rtc, in), TAG, "write time failed");
    ESP_RETURN_ON_ERROR(adopt_into_system_clock(in), TAG, "system clock update failed");
    return ESP_OK;
}

esp_err_t bsp_rtc_is_valid(bool *valid)
{
    ESP_RETURN_ON_FALSE(valid, ESP_ERR_INVALID_ARG, TAG, "null out");
    ESP_RETURN_ON_FALSE(s_rtc, ESP_ERR_INVALID_STATE, TAG, "rtc not initialized");
    return pcf8563_is_valid(s_rtc, valid);
}

#else /* !BOARD_HAS_RTC_PCF8563 */

esp_err_t bsp_rtc_init(void)
{
    ESP_LOGD(TAG, "no RTC on this board profile");
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t bsp_rtc_get_time(struct tm *out)      { (void)out;   return ESP_ERR_NOT_SUPPORTED; }
esp_err_t bsp_rtc_set_time(const struct tm *in) { (void)in;    return ESP_ERR_NOT_SUPPORTED; }
esp_err_t bsp_rtc_is_valid(bool *valid)         { (void)valid; return ESP_ERR_NOT_SUPPORTED; }

#endif /* BOARD_HAS_RTC_PCF8563 */
