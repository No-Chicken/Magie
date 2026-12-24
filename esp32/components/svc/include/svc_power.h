/*
 * svc_power：电源策略与动作。拥有充电限流、按键时长和低电保护的默认配置，
 * 通过 BSP 应用硬件策略，并提供状态查询与关机接口。
 */
#pragma once

#include <stdbool.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 初始化 PMIC 并应用默认电源策略。
 *
 * 由启动入口在 UI 和采集任务启动前串行调用，不支持并发初始化。
 * 成功后重复调用不重写配置；失败后可在启动阶段重试。
 * 配置项独立尝试，返回第一个失败码；失败不禁用电量采集。
 * 未装配 PMIC 时返回 ESP_ERR_NOT_SUPPORTED。
 */
esp_err_t svc_power_init(void);

/** 显示与 app_bridge 就绪后初始化；模式切换由 LVGL 生命周期串行调用。
 * 保留屏幕和输入；退出先恢复 CPU，IMU 在采集任务异步恢复。 */
esp_err_t svc_power_management_init(void);
esp_err_t svc_power_low_power_set(bool enabled);
bool svc_power_low_power_get(void);
/* LVGL 发布锁屏静止条件；输入或外部事件先唤醒，再更新界面。 */
void svc_power_sleep_ready_set(bool ready);
/* 画面已经全黑。触摸不再唤醒，进入 Light-sleep 时屏幕驱动芯片随之休眠，唤醒时先恢复。 */
void svc_power_screen_off_set(bool off);
void svc_power_wake(void);
bool svc_power_touch_wake_take(void);

/** @brief 软件告警与硬件低电保护共用的策略阈值；纯内存读，初始化前也可调用。 */
int svc_power_battery_warn_percent_get(void);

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

/**
 * @brief 电池与充电器状态，给 UI 画图标用。
 *
 * 刻意不是 BSP 的 bsp_pmic_status_t：UI 层不许包 BSP 头（见
 * components/ui/README.md 的硬性限制第 1 条），而且这里少了几个 UI 用不上的
 * 字段。充电阶段做成字符串而不是枚举，因为 UI 只是拿去显示，不需要判断。
 */
typedef struct {
    int  percent;       /**< 0..100，-1 表示没检测到电池（只插 USB 跑）。 */
    int  millivolts;    /**< 电池电压 mV，读不到时为 0。可以用来交叉验证
                             上面那个百分比——它是芯片估的，不是量的。     */
    bool charging;      /**< 正在充。充满后变 false，所以和 usb_present
                             不是同一个问题。                             */
    bool usb_present;   /**< USB 插着。                                   */
    bool battery_present;
    const char *stage;  /**< 充电阶段的可读名（"恒流"/"充满"/…）。永不为
                             NULL，静态字符串，不用释放。                 */
} svc_battery_t;

/**
 * @brief 读一次电池状态。
 *
 * 每次调用都真的走 I2C 读 PMIC，所以不要放进每帧都跑的 LVGL 回调里——
 * 这条总线上还挂着触摸控制器。要连续显示的话，用 task_pmic 已经在推的
 * 那条快照通道（电量，`app_snapshot_battery_get()`）和
 * APP_EVT_CHARGING_CHANGED 广播（充电状态），这个函数留给「打开某个页面时
 * 读一次」的场景。
 *
 * @return PMIC 不在或没初始化时返回错误，此时 @p out 不被修改。
 */
esp_err_t svc_power_battery_get(svc_battery_t *out);

#ifdef __cplusplus
}
#endif
