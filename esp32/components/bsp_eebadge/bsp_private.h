/*
 * BSP 内部 API。不属于对外接口：只有 components/bsp_eebadge 里的文件可以 include 它。
 * 它存在的意义是让各外设封装和 bsp_selftest.c 能拿到共用总线和面板状态，而不必把这两样
 * 暴露给 BSP 之上的调用方。
 */
#pragma once

#include <stdbool.h>

#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 共用的 I2C 总线句柄，还没初始化则为 NULL。 */
i2c_master_bus_handle_t bsp_priv_i2c_bus(void);

/** @brief 如果共用 I2C 总线还没起来就把它拉起来。 */
esp_err_t bsp_priv_i2c_init(void);

/** @brief 面板和它的 IO 句柄都初始化好了才为 true。 */
bool bsp_priv_display_ready(void);

#ifdef __cplusplus
}
#endif
