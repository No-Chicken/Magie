/*
 * svc_power —— 电源动作。
 *
 * 单独一个文件而不是塞进 svc_settings：关机是一次性动作，不是「有当前值的
 * 设置项」，两者的生命周期和所有权模型不一样。
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 关机。不返回。
 *
 * 走 BSP 让 AXP2101 真正切断电源：除 VRTC 外所有电源轨都断开，所以 RTC 继续
 * 走时，要靠电源键或插充电器才能重新开机。PMIC 关不掉时（没这颗芯片、I2C
 * 挂了）退回深度睡眠，那种情况下需要按复位键才能回来。
 *
 * 存在这个模块的原因是 UI 层不允许直接调用 esp_sleep_* 之类的硬件接口
 * （见 components/ui/README.md 的硬性限制第 1 条）。
 */
void svc_power_off(void);

#ifdef __cplusplus
}
#endif
