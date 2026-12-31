/*
 * 用户按键。
 *
 * 采样和消抖跑在 BSP 自己的一个任务里，所以回调不是中断上下文 —— 可以阻塞、可以走
 * I2C。板子上有几个键、接在哪个引脚，是板型 profile 的事，这里只有身份标识。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "sdkconfig.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 哪个键。与板子无关的身份标识，永远不是引脚号。
 *
 * BSP_BUTTON_POWER 同时是 PMIC 的开机键。BSP 仅通知消抖后的按下与松开，
 * 长按开关机由硬件处理。
 */
typedef enum {
    BSP_BUTTON_USER = 0,   /**< 通用的那个键。          */
    BSP_BUTTON_POWER,      /**< 同时是 PMIC 的电源键。  */
    BSP_BUTTON_COUNT,
} bsp_button_id_t;

/**
 * @brief 键做了什么。
 *
 * 用户键长按在越过门限的那一刻就上报，此时键还按着 —— 等到松手才报会让 UI 显得迟钝。因此
 * 一次演变成长按的按压绝不会再产生一个短按事件。
 *
 * SHORT 和 DOUBLE 也是互斥的，而双击的代价就在这里：开了双击检测之后，短按不能在
 * 松手时上报，因为可能还有第二次按压要来。它会被压住，直到双击窗口过期。当这点延迟
 * 比双击手势本身更重要时，给 bsp_button_init() 传 double_click_ms = 0。
 *
 * 板子没装的键什么都不报，而不是报「从未按下」，这样 handler 不需要按板型写特例。
 */
typedef enum {
    BSP_BUTTON_EVENT_SHORT_PRESS = 0,
    BSP_BUTTON_EVENT_DOUBLE_PRESS,
    BSP_BUTTON_EVENT_LONG_PRESS,
    BSP_BUTTON_EVENT_POWER_DOWN,
    BSP_BUTTON_EVENT_POWER_UP,
} bsp_button_event_t;

/**
 * @brief 按键事件回调。
 *
 * 跑在 BSP 自己的按键任务里，不是中断上下文，所以可以阻塞、可以用 I2C。但碰任何
 * LVGL 对象之前仍然必须先取 LVGL 互斥锁（bsp_display_lock()）。
 *
 * @param id    哪个键
 * @param event 它做了什么
 */
typedef void (*bsp_button_cb_t)(bsp_button_id_t id, bsp_button_event_t event,
                                void *user_data);

/**
 * @brief 开始监听这块板子装了的每个键。
 *
 * 采样间隔和消抖由硬件决定（键上有 RC 滤波），不可调。下面那两个门限可调，因为它们
 * 是手感决策，不是板子的属性。
 *
 * 再调一次只会换掉回调，不重启采样器，所以后来的调用方可以接管按键。门限不会被重读。
 *
 * @param cb              每识别到一个事件就调；传 NULL 表示只想启用
 *                        bsp_button_is_pressed()
 * @param long_press_ms   按住多久算长按；0 表示用 BSP 默认值（1000 ms）
 * @param double_click_ms 松手后再等多久没有第二次按压才判定为单击。**0 表示完全关掉
 *                        双击**，此时短按在松手即上报、没有额外延迟。确实需要双击时，
 *                        300 ms 是个合理的起点。
 * @param user_data       原样回传给 @p cb
 */
esp_err_t bsp_button_init(bsp_button_cb_t cb, uint32_t long_press_ms,
                          uint32_t double_click_ms, void *user_data);

/**
 * @brief @p id 正被物理按住时为 true。
 *
 * 答案取自事件所用的同一份消抖状态，所以不会和事件互相矛盾。这块板子没装的键返回
 * false，bsp_button_init() 之前也返回 false。
 */
bool bsp_button_is_pressed(bsp_button_id_t id);

/* A physical USER key is present and the debouncer has started. */
bool bsp_button_user_available(void);

/**
 * @brief 所有键已松开、消抖结束且没有等待双击时为 true。
 *
 * 返回单次原子快照；新 GPIO 按压或调试注入会立即清掉就绪状态。初始化前及 IRQ
 * 不可用时为 false，此时仍保持轮询输入；没有按键的板型始终返回 true。
 */
bool bsp_button_sleep_ready(void);

#if CONFIG_MAGIE_EEDB
/* 仅开发固件：EEDB 调试桥模拟按住 / 松开，叠加在物理电平上。 */
void bsp_button_inject(bsp_button_id_t id, bool pressed);
#endif

#ifdef __cplusplus
}
#endif
