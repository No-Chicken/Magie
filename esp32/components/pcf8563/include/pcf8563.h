/*
 * PCF8563 实时时钟，走新版 I2C master 总线。
 *
 * 自己写的，因为组件库里没有一个合适的：esp-idf-lib 那个驱动要老的 i2cdev 层，
 * zorxx/rtci2c 坚持自己创建总线（而我们是和另外五颗芯片共用一条），lewisxhe/sensorlib
 * 是一棵 62 MB 的 C++ 树。
 *
 * 闹钟和定时器中断是刻意不实现的：这块板子上 PCF8563 的 INT 脚没有连线，做了也没人能
 * 观察到。
 */
#pragma once

#include <stdbool.h>
#include <time.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 默认 7 位地址。PCF8563 没有地址引脚。 */
#define PCF8563_I2C_ADDR  (0x51)

/** @brief 不透明的设备句柄。 */
typedef struct pcf8563_t *pcf8563_handle_t;

/**
 * @brief 在一条已经初始化好的 I2C master 总线上挂上 PCF8563。
 *
 * 它不往芯片里写任何东西，所以分辨不出器件在不在位 —— 想知道就调用
 * pcf8563_is_valid() 或者 pcf8563_get_time()。
 *
 * @param bus           一个已打开的 i2c_master_bus_handle_t
 * @param addr          7 位地址，通常就是 PCF8563_I2C_ADDR
 * @param scl_speed_hz  这个器件的总线速率
 * @param[out] out      接收句柄
 */
esp_err_t pcf8563_create(i2c_master_bus_handle_t bus, uint8_t addr,
                         uint32_t scl_speed_hz, pcf8563_handle_t *out);

/** @brief 摘掉并释放。传 NULL 也是安全的。 */
esp_err_t pcf8563_delete(pcf8563_handle_t handle);

/**
 * @brief 读当前时间。
 *
 * 只填 tm_sec/min/hour/mday/mon/year/wday；tm_yday 和 tm_isdst 清零。如果
 * pcf8563_is_valid() 说振荡器停过，那么返回的时间是没有意义的 —— 这个函数不替你检查那
 * 一项，好让调用方仍然能看到芯片里存的到底是什么。
 *
 * 年份用 2000..2099 表示（见 pcf8563_set_time()）。
 */
esp_err_t pcf8563_get_time(pcf8563_handle_t handle, struct tm *out);

/**
 * @brief 写入时间，期间会把计数链停住。
 *
 * 芯片存的是两位年份加一个世纪标志位，而这个标志位的含义，数据手册是留给软件自己定的。
 * 这个驱动挑了最简单可用的约定：写的时候这一位恒为 0，读的时候忽略它，于是可表示范围就是
 * 2000-01-01 .. 2099-12-31。超出这个范围一律以 ESP_ERR_INVALID_ARG 拒绝。
 *
 * 写入同时会清掉电压过低标志，所以此后 pcf8563_is_valid() 会报 true，直到芯片下一次
 * 掉电。
 */
esp_err_t pcf8563_set_time(pcf8563_handle_t handle, const struct tm *in);

/**
 * @brief 读电压过低标志：false 表示这个时间不可信。
 *
 * 只要供电掉到了低到振荡器可能已经停了的程度，芯片就会置上 VL，而且只有一次写入才能清掉
 * 它。所以 false 的意思是「从没被置过，或者置过之后又掉过电」—— 在第一次开机时这是正常
 * 状态，不是故障。
 */
esp_err_t pcf8563_is_valid(pcf8563_handle_t handle, bool *valid);

#ifdef __cplusplus
}
#endif
