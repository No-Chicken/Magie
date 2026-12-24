#pragma once
#include <stdbool.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
/* 初始化动态调频，活动模式持有性能锁；不改变屏幕或输入的供电。 */
esp_err_t bsp_power_management_init(void);
esp_err_t bsp_power_low_power_set(bool enabled);
/* UI 发布静止条件；适配器进入暂停前再次检查硬件输入。 */
void bsp_power_sleep_ready_set(bool ready);
bool bsp_power_sleep_ready(void);
/* 画面已全黑：只有按键能唤醒，触摸不再产生中断，下次空闲时面板一起休眠。 */
void bsp_power_screen_off_set(bool off);
bool bsp_power_screen_off(void);
void bsp_power_wake(void);
void bsp_power_wake_from_isr(void);
void bsp_power_touch_wake_from_isr(void);
bool bsp_power_touch_wake_take(void);
#ifdef __cplusplus
}
#endif
