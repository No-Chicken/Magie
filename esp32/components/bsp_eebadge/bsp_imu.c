/*
 * IMU block of the BSP: QMI8658A 6-axis accelerometer + gyroscope.
 *
 * Polled, never interrupt-driven -- the part's INT1/INT2 pins carry no net on
 * this board (see BOARD_IMU_INT), so there is nothing to hang an ISR off.
 */
#include "sdkconfig.h"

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
 * 62.5 Hz on both sensors. qmi8658_init() leaves the part at 1000 Hz, which is
 * for motion capture, not for a badge that only wants orientation and gross
 * motion -- and every one of those samples costs current the battery pays for.
 * 62.5 Hz is still well above anything the UI can react to.
 */
#define IMU_ACCEL_ODR   QMI8658_ACCEL_ODR_62_5HZ
#define IMU_GYRO_ODR    QMI8658_GYRO_ODR_62_5HZ
/*
 * +/-4 g holds gravity plus a hard shake without clipping, and halves the LSB
 * over the driver's 8 g default. +/-512 dps likewise covers a wrist flick.
 */
#define IMU_ACCEL_RANGE QMI8658_ACCEL_RANGE_4G
#define IMU_GYRO_RANGE  QMI8658_GYRO_RANGE_512DPS

static qmi8658_dev_t s_dev;
static bool          s_ready = false;

esp_err_t bsp_imu_init(void)
{
    if (s_ready) {
        return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(bsp_priv_i2c_init(), TAG, "i2c init failed");

    /* qmi8658_init() checks WHO_AM_I itself and returns ESP_ERR_NOT_FOUND when
       it does not read back 0x05, so a missing or wrongly-strapped part is
       caught here rather than showing up later as nonsense readings. */
    ESP_RETURN_ON_ERROR(qmi8658_init(&s_dev, bsp_priv_i2c_bus(), BOARD_I2C_ADDR_IMU),
                        TAG, "qmi8658 not responding at 0x%02X", BOARD_I2C_ADDR_IMU);

    ESP_RETURN_ON_ERROR(qmi8658_set_accel_range(&s_dev, IMU_ACCEL_RANGE), TAG, "accel range failed");
    ESP_RETURN_ON_ERROR(qmi8658_set_accel_odr(&s_dev, IMU_ACCEL_ODR),     TAG, "accel odr failed");
    ESP_RETURN_ON_ERROR(qmi8658_set_gyro_range(&s_dev, IMU_GYRO_RANGE),   TAG, "gyro range failed");
    ESP_RETURN_ON_ERROR(qmi8658_set_gyro_odr(&s_dev, IMU_GYRO_ODR),       TAG, "gyro odr failed");

    s_ready = true;
    ESP_LOGI(TAG, "QMI8658A ready (+/-4g, +/-512dps, 62.5 Hz)");
    return ESP_OK;
}

esp_err_t bsp_imu_read(bsp_imu_data_t *out)
{
    ESP_RETURN_ON_FALSE(out, ESP_ERR_INVALID_ARG, TAG, "null out");
    ESP_RETURN_ON_FALSE(s_ready, ESP_ERR_INVALID_STATE, TAG, "imu not initialized");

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

esp_err_t bsp_imu_init(void)
{
    ESP_LOGD(TAG, "no IMU on this board profile");
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t bsp_imu_read(bsp_imu_data_t *out)
{
    (void)out;
    return ESP_ERR_NOT_SUPPORTED;
}

#endif /* BOARD_HAS_IMU_QMI8658A */
