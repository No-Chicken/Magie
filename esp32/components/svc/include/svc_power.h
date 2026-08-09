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
 * 目前的实现是进入深度睡眠（唤醒源未配置，等价于需要按复位键才能回来）。
 * 板子上的 AXP2101 PMIC 支持真正切断电源，但驱动还没有做（board.h 里只有
 * I2C 地址），等驱动就位后把实现换掉即可，调用方不用改。
 *
 * 存在这个模块的原因是 UI 层不允许直接调用 esp_sleep_* 之类的硬件接口
 * （见 components/ui/README.md 的硬性限制第 1 条）。
 */
void svc_power_off(void);

#ifdef __cplusplus
}
#endif
