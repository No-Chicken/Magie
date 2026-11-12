/*
 * PMIC：AXP2101（电量 / 充电 / VBUS / 关机）。
 *
 * 这颗芯片的 DCDC/ALDO 各路给面板、codec 和 SoC 供电，所以本 BSP 只读状态、只碰充电
 * 和按键那几个寄存器，绝不动电压轨设置 —— bootloader 已经把它们配到能用的状态了。
 *
 * 电源键直接接在 PMIC 上，长按开/关机是硬件行为，固件既不参与也无法拦。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief PMIC 当前处于充电的哪个阶段。
 *
 * 之所以与 bsp_pmic_status_t::charging 分开报告：那个标志分不清「充满」和
 * 「没插线」—— 两种情况它都是 false，而 UI 想给这两种画不同的图标。
 */
typedef enum {
    BSP_PMIC_CHARGE_NONE = 0,  /**< 没在充（没插线，或被禁止）。 */
    BSP_PMIC_CHARGE_TRICKLE,   /**< 涓流：电池深度放电过。       */
    BSP_PMIC_CHARGE_PRE,       /**< 预充。                       */
    BSP_PMIC_CHARGE_CC,        /**< 恒流：绝大部分电量在这一段。 */
    BSP_PMIC_CHARGE_CV,        /**< 恒压：快满了。               */
    BSP_PMIC_CHARGE_DONE,      /**< 已充满。                     */
} bsp_pmic_charge_state_t;

/** @brief 从 PMIC 读回来的电池和充电状态。 */
typedef struct {
    int  battery_percent;   /**< 0..100，检测不到电池时为 -1。 */
    int  battery_mv;        /**< 电池电压（mV），取不到时为 0。 */
    bool charging;          /**< 此刻正在充电。                 */
    bool vbus_present;      /**< USB 供电已插入。               */
    bool battery_connected;
    bsp_pmic_charge_state_t charge_state;
} bsp_pmic_status_t;

/** @brief 拉起 PMIC 并使能它的测量通道。可重复调用。 */
esp_err_t bsp_pmic_init(void);

/** @brief 读当前的电池和充电状态。 */
esp_err_t bsp_pmic_get_status(bsp_pmic_status_t *out);

/** @brief 充电阶段对应的可读名字，给 UI / 日志用。 */
const char *bsp_pmic_charge_state_str(bsp_pmic_charge_state_t state);

/**
 * @brief 打开 PMIC 自己的低电保护。
 *
 * 两个门限都由芯片在硬件里执行，所以固件跑挂了它们仍然有效 —— 这正是它的意义。
 * 把锂电池过放是不可逆的损伤，而一个轮询任务不能算安全机制。
 *
 * @param warn_percent      低于此值触发告警 IRQ；会被夹到 5..20。
 * @param shutdown_percent  低于此值 PMIC 直接断电；会被夹到 0..15。
 *                          0 表示关掉这个断电门限。
 */
esp_err_t bsp_pmic_set_battery_protection(int warn_percent, int shutdown_percent);

/**
 * @brief 电源键要按住多久。与板子无关，取值是芯片自己的档位。
 *
 * 这些是 AXP2101 的离散寄存器值，不是自由计时器。按键直接接在 PMIC 上，所以两个
 * 门限都由硬件执行、固件完全不参与 —— 这也是为什么固件根本读不到这个键时它们照样
 * 生效（见 BSP_BUTTON_POWER）。
 */
typedef enum {
    BSP_PMIC_PRESS_ON_128MS = 0,
    BSP_PMIC_PRESS_ON_512MS,
    BSP_PMIC_PRESS_ON_1S,
    BSP_PMIC_PRESS_ON_2S,
} bsp_pmic_press_on_t;

typedef enum {
    BSP_PMIC_PRESS_OFF_4S = 0,
    BSP_PMIC_PRESS_OFF_6S,
    BSP_PMIC_PRESS_OFF_8S,
    BSP_PMIC_PRESS_OFF_10S,
} bsp_pmic_press_off_t;

/**
 * @brief 设置电源键的长按门限。
 *
 * 两个值都存在 PMIC 的寄存器里，掉电后仍保留（PMIC 靠 VRTC 活着），但电池被物理
 * 断开就会复位。所以要在开机流程里调它，而不是指望「设过一次就一直是那样」。
 */
esp_err_t bsp_pmic_set_key_timing(bsp_pmic_press_on_t on, bsp_pmic_press_off_t off);

/**
 * @brief 读回电源键的长按门限。两个指针都可以为 NULL。
 */
esp_err_t bsp_pmic_get_key_timing(bsp_pmic_press_on_t *on, bsp_pmic_press_off_t *off);

/**
 * @brief 设置充电限流，单位 mA。
 *
 * 会向下取整到芯片最近的档位（100..1000 mA，步进不均匀），因为向上取整会超过调用方
 * 有意选定的上限 —— 那往往是一块小电芯的数据手册最大值。低于 100 mA 的值表示禁止
 * 充电。
 *
 * 这个值要配着电芯来定：拿 1 A 去充一块小软包，就是它鼓包的原因。
 *
 * @param milliamps  0，或 100..1000。
 */
esp_err_t bsp_pmic_set_charge_current(int milliamps);

/** @brief 读回充电限流（mA），失败返回 -1。 */
int bsp_pmic_get_charge_current(void);

/* ---------------------------------------------------------------------------
 * 中断。
 *
 * PMIC 的 IRQ 脚接到了 SoC 上（开漏、低有效、内部上拉、下降沿触发）。它的用处是把
 * 「插拔充电器」这类本质上是事件的东西变成事件，而不是靠轮询去逼近 —— 轮询在响应
 * 延迟和总线占用之间只能取舍，两头都不理想，而这条总线上还挂着触摸控制器。
 *
 * 用法上有个硬约束：清中断要走 I2C，而 I2C 不能在 ISR 里做。所以这里的分工是
 * ISR 只负责「叫醒」，真正的读状态 + 清标志由被叫醒的那个任务完成。
 * ------------------------------------------------------------------------- */

/** @brief 要让 PMIC 在哪些事情上拉低 IRQ 脚。可以按位或。 */
typedef enum {
    BSP_PMIC_IRQ_VBUS_INSERT   = 1u << 0,  /**< 充电器插入。           */
    BSP_PMIC_IRQ_VBUS_REMOVE   = 1u << 1,  /**< 充电器拔出。           */
    BSP_PMIC_IRQ_CHARGE_DONE   = 1u << 2,  /**< 充满。                 */
    BSP_PMIC_IRQ_CHARGE_START  = 1u << 3,  /**< 开始充电。             */
    BSP_PMIC_IRQ_BATT_WARN     = 1u << 4,  /**< 电量跌到告警门限。     */
} bsp_pmic_irq_t;

/**
 * @brief ISR 里调用的回调，用来叫醒真正干活的那个任务。
 *
 * **这是在中断上下文里跑的**，所以只能做 ISR 安全的事 —— 典型就是
 * xTaskNotifyFromISR() 或者 xSemaphoreGiveFromISR()。不要在里面碰 I2C、不要打日志。
 */
typedef void (*bsp_pmic_irq_cb_t)(void *arg);

/**
 * @brief 配置 IRQ 引脚并使能选中的那几个中断源。
 *
 * 板型里没有接 IRQ 引脚时返回 ESP_ERR_NOT_SUPPORTED，所以调用方可以无条件调它、
 * 失败就退回轮询。
 *
 * @param mask  想要的中断源，bsp_pmic_irq_t 的按位或。
 * @param cb    ISR 上下文的回调，见 bsp_pmic_irq_cb_t 的警告。
 * @param arg   原样传给 @p cb。
 */
esp_err_t bsp_pmic_irq_enable(uint32_t mask, bsp_pmic_irq_cb_t cb, void *arg);

/**
 * @brief 取一次中断标志的快照，并把 PMIC 里的标志清掉。
 *
 * 在任务上下文里调（要走 I2C）。返回的是 bsp_pmic_irq_t 的按位或，表示自上次调用
 * 以来发生过哪些事。
 *
 * 一次要读全部而不是逐个问：AXP2101 的标志是锁存的，而三个状态寄存器读一次就能
 * 覆盖全部中断源，分开读只是多花总线时间。清标志同样是必须的 —— 不清，IRQ 脚会
 * 一直保持低电平，而下降沿触发的中断就再也不会来第二次。
 *
 * @param out_flags  发生过的事件；可以为 NULL（表示只想清标志）。
 */
esp_err_t bsp_pmic_irq_read_and_clear(uint32_t *out_flags);

/**
 * @brief 给板子断电。成功时不会返回。
 *
 * 这是真的断电，不是睡眠：PMIC 会断开电池 FET，系统一直保持关闭，直到电源键或
 * 充电器把它唤醒。
 *
 * 长按开机门限见 bsp_pmic_set_key_timing()。注意这块板子上电源键的固件读取支路
 * 当前不导通（待换 MOS 管），但长按开关机是 PMIC 硬件行为，不受影响。
 */
esp_err_t bsp_pmic_shutdown(void);

#ifdef __cplusplus
}
#endif
