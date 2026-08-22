/*
 * BSP 的 IMU 部分：QMI8658A 六轴加速度计 + 陀螺仪。
 *
 * 只能轮询，不可能中断驱动 —— 这个器件的 INT1/INT2 在这块板子上没有连线
 * （见 BOARD_IMU_INT），根本没有地方挂 ISR。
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
/* 注意：这个厂商头文件把它的 `extern "C"` 块闭在自己的 include guard 之外，所以从
   C++ 里 include 两次会多出一个游离的花括号。只从 C 里 include 它，像这里这样。 */
#include "qmi8658.h"
#endif

static const char *TAG = "bsp_imu";

#if BOARD_HAS_IMU_QMI8658A

/*
 * 芯片的 ODR 档位，成对列出，好让加速度计和陀螺仪始终跑同一个速率 —— 同时读两者的调用方
 * 想要的是一个采样一个时间戳，不是两个传感器各自漂开。表里的速率是芯片的标称值；这张表
 * 是按 bsp_imu_rate_t 索引的，所以顺序必须保持一致。
 *
 * qmi8658_init() 会把器件留在 1000 Hz，那是给动作捕捉用的，不是给胸牌用的，而且每一个
 * 那样的采样耗掉的电流都是电池在付。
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
 * ±4 g 装得下重力加上一次用力摇晃而不削顶，同时比驱动默认的 8 g 把 LSB 减半。
 * ±512 dps 同样够覆盖一次手腕抖动。
 */
#define IMU_ACCEL_RANGE QMI8658_ACCEL_RANGE_4G
#define IMU_GYRO_RANGE  QMI8658_GYRO_RANGE_512DPS

static qmi8658_dev_t  s_dev;
static bool           s_ready   = false;
/* 和 s_ready 分开记：一个被禁用的 IMU 仍然是初始化过的，重新使能它不该再做一遍
   WHO_AM_I 检查和量程配置。 */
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
        /* 已经起来了：只应用速率，别的一概不动，这样第二个调用方就不会悄悄把某人关掉的
           IMU 又打开。 */
        return apply_rate(rate);
    }
    ESP_RETURN_ON_FALSE((unsigned)rate < IMU_RATE_N, ESP_ERR_INVALID_ARG,
                        TAG, "bad rate %d", (int)rate);
    ESP_RETURN_ON_ERROR(bsp_priv_i2c_init(), TAG, "i2c init failed");

    /* qmi8658_init() 自己会查 WHO_AM_I，读不到 0x05 时返回 ESP_ERR_NOT_FOUND，所以
       器件不在或者地址脚接错，会在这里就被抓住，而不是后面表现为一堆胡乱的读数。 */
    ESP_RETURN_ON_ERROR(qmi8658_init(&s_dev, bsp_priv_i2c_bus(), BOARD_I2C_ADDR_IMU),
                        TAG, "qmi8658 not responding at 0x%02X", BOARD_I2C_ADDR_IMU);

    ESP_RETURN_ON_ERROR(qmi8658_set_accel_range(&s_dev, IMU_ACCEL_RANGE), TAG, "accel range failed");
    ESP_RETURN_ON_ERROR(qmi8658_set_gyro_range(&s_dev, IMU_GYRO_RANGE),   TAG, "gyro range failed");
    ESP_RETURN_ON_ERROR(apply_rate(rate), TAG, "odr failed");

    /*
     * 等第一次转换完成再宣布 IMU 就绪。厂商驱动使能传感器之后立刻返回，所以一次落在
     * 第一个采样之前的读会拿到仍然全 1 的输出寄存器 —— 那会同时在每个轴上放大成一个
     * 满量程值（实测：-4.00/-4.00/-4.00 g，陀螺仪钉在 512 dps）。这不是一个物理上讲得
     * 通的采样，但下游没有任何办法分辨，于是它会作为一次剧烈冲击送到摇一摇检测或游戏里。
     *
     * 按这个 BSP 会配的最慢速率算两个采样周期（31 Hz -> 32 ms）就够了还有余量，而且这段
     * 只在启动时跑一次。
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
        /* 和 bsp_imu_init() 里同一个「第一次转换」问题 —— 重新使能会重启 ADC，所以在第一个
           新采样落地之前，输出寄存器里都是旧的。 */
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
    /* 宁可拒绝，也不要把芯片被关掉之前做的最后一次转换交出去 —— 那读起来会像一个纹丝
       不动的胸牌。 */
    ESP_RETURN_ON_FALSE(s_enabled, ESP_ERR_INVALID_STATE, TAG, "imu disabled");

    qmi8658_data_t raw;
    ESP_RETURN_ON_ERROR(qmi8658_read_sensor_data(&s_dev, &raw), TAG, "read failed");

    /* 在默认单位模式下，驱动回的是 milli-g 和 度/s。我们的 API 用 g，所以给加速度换算；
       陀螺仪原样透传。 */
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
