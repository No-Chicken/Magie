/*
 * BSP 内部 API。不属于对外接口：只有 components/bsp_magie 里的文件可以 include 它。
 * 它存在的意义是让各外设封装共用同一条 I2C 总线，而不必把总线句柄暴露给 BSP 之上的
 * 调用方。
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

/** @brief 共用的 GPIO ISR 服务（IRAM 标志），只安装一次；可重复调用。 */
esp_err_t bsp_priv_gpio_isr_init(void);
/* 触摸能否产生中断并从 Light-sleep 唤醒。打开后由下一次重新布防使能中断。 */
void bsp_priv_touch_wakeup_set(bool enabled);
/* LVGL 恢复后确认触摸已释放，再重新布防单次唤醒 IRQ。 */
void bsp_priv_touch_wakeup_rearm(void);

#ifdef __cplusplus
}
#endif
