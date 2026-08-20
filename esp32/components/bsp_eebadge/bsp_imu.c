/*
 * IMU block of the BSP: QMI8658A 6-axis accelerometer + gyroscope.
 *
 * Polled, never interrupt-driven -- the part's INT1/INT2 pins carry no net on
 * this board (see BOARD_IMU_INT), so there is nothing to hang an ISR off.
 */
#include "sdkconfig.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_check.h"
#include "esp_log.h"

#include "bsp_eebadge.h"
#include "bsp_private.h"
#include "boards/board_select.h"

#if BOARD_HAS_IMU_QMI8658A
/* Note: this vendor header closes its `extern "C"` block outside its own include
   guard, so including it twice from C++ emits a stray brace. Only ever include
   it from C, as here. */
#include "qmi8658.h"
#endif

static const char *TAG = "bsp_imu";

#if BOARD_HAS_IMU_QMI8658A

/*
 * The chip's ODR steps, paired so the accelerometer and gyroscope always run at
 * the same rate -- a caller reading both wants one timestamp per sample, not two
 * sensors drifting apart. Rates are the chip's nominal values; the table is
 * indexed by bsp_imu_rate_t, so it must stay in that order.
 *
 * qmi8658_init() leaves the part at 1000 Hz, which is for motion capture, not for
 * a badge, and every one of those samples costs current the battery pays for.
 */
static const struct {
    qmi8658_accel_odr_t accel;
    qmi8658_gyro_odr_t  gyro;
    int                 hz;
} s_rates[] = {
    [BSP_IMU_RATE_LOW]    = { QMI8658_ACCEL_ODR_31_25HZ, QMI8658_GYRO_ODR_31_25HZ, 31  },
    [BSP_IMU_RATE_NORMAL] = { QMI8658_ACCEL_ODR_62_5HZ,  QMI8658_GYRO_ODR_62_5HZ,  62  },
    [BSP_IMU_RATE_HIGH]   = { QMI8658_ACCEL_ODR_125HZ,   QMI8658_GYRO_ODR_125HZ,   125 },
};

#define IMU_RATE_N  (sizeof(s_rates) / sizeof(s_rates[0]))

/*
 * +/-4 g holds gravity plus a hard shake without clipping, and halves the LSB
 * over the driver's 8 g default. +/-512 dps likewise covers a wrist flick.
 */
#define IMU_ACCEL_RANGE QMI8658_ACCEL_RANGE_4G
#define IMU_GYRO_RANGE  QMI8658_GYRO_RANGE_512DPS

static qmi8658_dev_t  s_dev;
static bool           s_ready   = false;
/* Tracked separately from s_ready: a disabled IMU is still initialized, and
   re-enabling it must not repeat the WHO_AM_I check or the range setup. */
static bool           s_enabled = false;

static esp_err_t apply_rate(bsp_imu_rate_t rate)
{
    ESP_RETURN_ON_FALSE((unsigned)rate < IMU_RATE_N, ESP_ERR_INVALID_ARG,
                        TAG, "bad rate %d", (int)rate);
    ESP_RETURN_ON_ERROR(qmi8658_set_accel_odr(&s_dev, s_rates[rate].accel),
                        TAG, "accel odr failed");
    ESP_RETURN_ON_ERROR(qmi8658_set_gyro_odr(&s_dev, s_rates[rate].gyro),
                        TAG, "gyro odr failed");
    return ESP_OK;
}

int bsp_imu_rate_to_hz(bsp_imu_rate_t rate)
{
    return (unsigned)rate < IMU_RATE_N ? s_rates[rate].hz : 0;
}

esp_err_t bsp_imu_init(bsp_imu_rate_t rate)
{
    if (s_ready) {
        /* Already up: honour the rate but leave everything else alone, so a
           second caller cannot silently re-enable an IMU someone turned off. */
        return apply_rate(rate);
    }
    ESP_RETURN_ON_FALSE((unsigned)rate < IMU_RATE_N, ESP_ERR_INVALID_ARG,
                        TAG, "bad rate %d", (int)rate);
    ESP_RETURN_ON_ERROR(bsp_priv_i2c_init(), TAG, "i2c init failed");

    /* qmi8658_init() checks WHO_AM_I itself and returns ESP_ERR_NOT_FOUND when
       it does not read back 0x05, so a missing or wrongly-strapped part is
       caught here rather than showing up later as nonsense readings. */
    ESP_RETURN_ON_ERROR(qmi8658_init(&s_dev, bsp_priv_i2c_bus(), BOARD_I2C_ADDR_IMU),
                        TAG, "qmi8658 not responding at 0x%02X", BOARD_I2C_ADDR_IMU);

    ESP_RETURN_ON_ERROR(qmi8658_set_accel_range(&s_dev, IMU_ACCEL_RANGE), TAG, "accel range failed");
    ESP_RETURN_ON_ERROR(qmi8658_set_gyro_range(&s_dev, IMU_GYRO_RANGE),   TAG, "gyro range failed");
    ESP_RETURN_ON_ERROR(apply_rate(rate), TAG, "odr failed");

    /*
     * Wait for the first conversion before declaring the IMU ready. The vendor
     * driver enables the sensors and returns immediately, so a read that lands
     * before the first sample gets output registers that are still all-ones --
     * which scales to a full-range value on every axis at once (observed:
     * -4.00/-4.00/-4.00 g with the gyro pinned at 512 dps). That is not a
     * plausible physical sample, but nothing downstream can tell, so it would
     * reach a shake detector or a game as a violent jolt.
     *
     * Two sample periods at the slowest rate this BSP configures (31 Hz -> 32 ms)
     * covers it with margin, and this runs once at startup.
     */
    vTaskDelay(pdMS_TO_TICKS(70));

    s_ready   = true;
    s_enabled = true;
    ESP_LOGI(TAG, "QMI8658A ready (+/-4g, +/-512dps, %d Hz)", s_rates[rate].hz);
    return ESP_OK;
}

esp_err_t bsp_imu_set_rate(bsp_imu_rate_t rate)
{
    ESP_RETURN_ON_FALSE(s_ready, ESP_ERR_INVALID_STATE, TAG, "imu not initialized");
    ESP_RETURN_ON_ERROR(apply_rate(rate), TAG, "odr failed");
    ESP_LOGI(TAG, "rate now %d Hz", s_rates[rate].hz);
    return ESP_OK;
}

esp_err_t bsp_imu_enable(bool enable)
{
    ESP_RETURN_ON_FALSE(s_ready, ESP_ERR_INVALID_STATE, TAG, "imu not initialized");
    if (enable == s_enabled) {
        return ESP_OK;
    }

    const uint8_t flags = enable ? (QMI8658_ENABLE_ACCEL | QMI8658_ENABLE_GYRO)
                                 : QMI8658_DISABLE_ALL;
    ESP_RETURN_ON_ERROR(qmi8658_enable_sensors(&s_dev, flags), TAG,
                        "sensor %s failed", enable ? "enable" : "disable");

    if (enable) {
        /* Same first-conversion problem as in bsp_imu_init() -- re-enabling
           restarts the ADCs, so the output registers are stale until the first
           new sample lands. */
        vTaskDelay(pdMS_TO_TICKS(70));
    }

    s_enabled = enable;
    ESP_LOGI(TAG, "sensors %s", enable ? "enabled" : "disabled");
    return ESP_OK;
}

esp_err_t bsp_imu_read(bsp_imu_data_t *out)
{
    ESP_RETURN_ON_FALSE(out, ESP_ERR_INVALID_ARG, TAG, "null out");
    ESP_RETURN_ON_FALSE(s_ready, ESP_ERR_INVALID_STATE, TAG, "imu not initialized");
    /* Refuse rather than return the last conversion the chip made before it was
       switched off, which would read as a badge lying perfectly still. */
    ESP_RETURN_ON_FALSE(s_enabled, ESP_ERR_INVALID_STATE, TAG, "imu disabled");

    qmi8658_data_t raw;
    ESP_RETURN_ON_ERROR(qmi8658_read_sensor_data(&s_dev, &raw), TAG, "read failed");

    /* In its default unit mode the driver hands back milli-g and degrees/s.
       Our API is in g, so scale the accelerometer; the gyro passes through. */
    out->accel_x = raw.accelX / 1000.0f;
    out->accel_y = raw.accelY / 1000.0f;
    out->accel_z = raw.accelZ / 1000.0f;
    out->gyro_x  = raw.gyroX;
    out->gyro_y  = raw.gyroY;
    out->gyro_z  = raw.gyroZ;
    out->temperature = raw.temperature;
    return ESP_OK;
}

#else /* !BOARD_HAS_IMU_QMI8658A */

int bsp_imu_rate_to_hz(bsp_imu_rate_t rate)
{
    (void)rate;
    return 0;
}

esp_err_t bsp_imu_init(bsp_imu_rate_t rate)
{
    (void)rate;
    ESP_LOGD(TAG, "no IMU on this board profile");
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t bsp_imu_set_rate(bsp_imu_rate_t rate)
{
    (void)rate;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t bsp_imu_enable(bool enable)
{
    (void)enable;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t bsp_imu_read(bsp_imu_data_t *out)
{
    (void)out;
    return ESP_ERR_NOT_SUPPORTED;
}

#endif /* BOARD_HAS_IMU_QMI8658A */
