/*
 * RTC block of the BSP: PCF8563, driven by the local components/pcf8563 driver.
 *
 * The chip is treated as holding UTC, so the system clock it feeds is UTC too
 * and the usual TZ machinery (setenv("TZ", ...) + tzset()) works on top of it
 * unchanged. Storing local time instead would make every DST transition a
 * correctness problem for a badge that has no way to know the rules.
 *
 * No alarm support: the PCF8563's INT pin carries no net on this board, so an
 * alarm could not wake anything.
 */
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "sdkconfig.h"

#include "esp_check.h"
#include "esp_log.h"

#include "bsp_eebadge.h"
#include "bsp_private.h"
#include "boards/board_select.h"

#if BOARD_HAS_RTC_PCF8563
#include "pcf8563.h"
#endif

static const char *TAG = "bsp_rtc";

#if BOARD_HAS_RTC_PCF8563

static pcf8563_handle_t s_rtc = NULL;

/* Push a struct tm (UTC) into the system clock. */
static esp_err_t adopt_into_system_clock(const struct tm *utc)
{
    struct tm copy = *utc;   /* timegm() may normalize its argument */
    time_t epoch = timegm(&copy);
    if (epoch == (time_t)-1) {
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
        /* Attaching never talks to the bus, so this is the first real
           transaction -- a failure here means the part is not answering. */
        pcf8563_delete(s_rtc);
        s_rtc = NULL;
        ESP_RETURN_ON_ERROR(err, TAG, "rtc not responding at 0x%02X", BOARD_I2C_ADDR_RTC);
    }

    if (!valid) {
        /* Normal on a board whose backup cell has never been charged. Leave the
           system clock alone and let the caller decide what to do about it. */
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

    /* RTC first: if it rejects the value there is no point moving the system
       clock, and the two stay consistent. */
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
