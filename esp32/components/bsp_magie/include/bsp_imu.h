/*
 * IMU：六轴加速度计 + 陀螺仪（QMI8658A），挂共用 I2C 总线。
 *
 * S31 V2 的 INT2 接 GPIO5（见 BOARD_IMU_INT）；当前 API 提供轮询采样与传感器
 * 使能控制，中断采集与运动唤醒尚未接入。
 */
#pragma once

#include <stdbool.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 一个 IMU 采样。 */
typedef struct {
    float accel_x, accel_y, accel_z;  /**< 加速度，单位 g。        */
    float gyro_x,  gyro_y,  gyro_z;   /**< 角速度，单位 度/s。     */
    float temperature;                /**< 芯片温度，单位 摄氏度。 */
} bsp_imu_data_t;

/**
 * @brief 输出数据率。之所以是离散的几档而不是任意值，因为这是芯片自己的档位，
 *        不是可以随便分频的 —— 你要 40 Hz 它也只会悄悄落到某一档上，所以 API
 *        不假装能给。
 *
 * 按「谁来读这些数据」选，并且记住芯片的采样率至少要不低于调用方的轮询率，
 * 否则同一个采样会被读到两次：
 *   LOW    ~31 Hz  - 摇一摇、计步、判姿态
 *   NORMAL ~62 Hz  - 重力/倾斜控制的游戏；默认档
 *   HIGH  ~125 Hz  - 快速手势，或者任何要对陀螺仪积分的场合
 * 速率越高电流越大，这在电池供电的胸牌上就是「不要图省事留在芯片复位默认的
 * 1000 Hz」的理由。
 */
typedef enum {
    BSP_IMU_RATE_LOW = 0,
    BSP_IMU_RATE_NORMAL,
    BSP_IMU_RATE_HIGH,
} bsp_imu_rate_t;

/** @brief @p rate 对应的标称采样率（Hz），供调用方据此定自己的轮询间隔。
 *         非法档位返回 0。 */
int bsp_imu_rate_to_hz(bsp_imu_rate_t rate);

/**
 * @brief 以 @p rate 拉起 IMU，两个传感器都开。可重复调用。
 *
 * 先确认器件回的 WHO_AM_I 是预期值，再配置量程和输出数据率。
 *
 * 已经起来之后再调，只会应用 @p rate，所以调用方可以拿它单纯改速率，不必先拆掉。
 */
esp_err_t bsp_imu_init(bsp_imu_rate_t rate);

/**
 * @brief 改变正在运行的 IMU 的输出数据率。
 *
 * 下一个采样生效。不影响使能/禁用状态，所以给一个已禁用的 IMU 设速率，会存下来
 * 等下次使能时用。
 */
esp_err_t bsp_imu_set_rate(bsp_imu_rate_t rate);

/**
 * @brief 关掉或重新打开加速度计和陀螺仪的电。
 *
 * 禁用会让芯片停止转换，而电流就是花在转换上的；器件仍然配置好挂在总线上，所以
 * 重新使能只是一次寄存器写，也不会再做一遍 WHO_AM_I 检查。比如离开某个游戏页面
 * 时，用这个而不是重新初始化。
 *
 * 禁用期间 bsp_imu_read() 返回 ESP_ERR_INVALID_STATE 而失败，而不是回一个旧采样
 * —— 那看起来会像「胸牌一动不动」。
 */
esp_err_t bsp_imu_enable(bool enable);

/** @brief 读一个采样。init 之前或禁用期间返回 ESP_ERR_INVALID_STATE。 */
esp_err_t bsp_imu_read(bsp_imu_data_t *out);

#ifdef __cplusplus
}
#endif
