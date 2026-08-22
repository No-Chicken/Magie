/*
 * EEBadge 的 BSP（硬件为微雪 ESP32-S3-Touch-AMOLED-1.75）
 *
 * 自己写的板级支持包。板上所有外设都归它管 —— 屏幕（CO5300 AMOLED 走 QSPI +
 * LVGL adapter）、电容触摸、IMU、RTC、音频 codec、PMIC、用户按键 —— 每个都用
 * 一小组高层 API 暴露出去。不依赖微雪的 BSP。
 *
 * 实现是一个外设一个文件（bsp_display.c、bsp_imu.c……），外加 bsp_i2c.c 管
 * 那条被六个外设共用的总线。
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 这里是稳定的、与具体板子无关的 API。引脚、尺寸、装了哪些控制器都在选中的板型
 * 配置里（components/bsp_eebadge/boards/<board>/board.h），属于 BSP 实现的私有
 * 信息 —— BSP 之上的调用方绝不该依赖它们。
 */

/* 显示旋转，取值与 CO5300 用的面板 MADCTL 对应。 */
typedef enum {
    BSP_DISPLAY_ROTATE_0   = 0,
    BSP_DISPLAY_ROTATE_90  = 1,
    BSP_DISPLAY_ROTATE_180 = 2,
    BSP_DISPLAY_ROTATE_270 = 3,
} bsp_display_rotation_t;

/**
 * @brief 初始化整个显示栈并启动 LVGL。
 *
 * 拉起 QSPI、CO5300 面板、CST9217 触摸和 LVGL adapter 任务。
 * @return LVGL display 句柄，失败返回 NULL。
 */
lv_display_t *bsp_display_start(void);

/**
 * @brief 在自己的任务里碰任何 LVGL API 之前，先拿这把 LVGL 互斥锁。
 * @param timeout_ms  等待超时（ms），-1 表示无限等。
 */
esp_err_t bsp_display_lock(uint32_t timeout_ms);

/** @brief 释放 bsp_display_lock() 拿到的 LVGL 互斥锁。 */
void bsp_display_unlock(void);

/**
 * @brief 设置面板亮度（CO5300 命令 0x51）。
 * @param brightness_percent  0..100
 */
esp_err_t bsp_display_brightness_set(int brightness_percent);

/** @brief 取最后一次设置的亮度百分比（0..100），未就绪返回 -1。 */
int bsp_display_brightness_get(void);

/** @brief 设置显示旋转（写 CO5300 MADCTL）。 */
esp_err_t bsp_display_rotation_set(bsp_display_rotation_t rotation);

/* ---------------------------------------------------------------------------
 * 硬件自检
 *
 * 逐个探测各模块，按设备报告通过/失败。与板子无关：调用方拿到的是名字和结论，
 * 永远不会是地址或引脚号。
 * ------------------------------------------------------------------------- */

/** @brief 一项自检的结果。 */
typedef enum {
    BSP_SELFTEST_PASS = 0,  /**< 设备按预期应答了。                   */
    BSP_SELFTEST_FAIL,      /**< 本该在的设备没应答。                 */
    BSP_SELFTEST_SKIP,      /**< 这块板子没装 / 没编进来。            */
    BSP_SELFTEST_UNKNOWN,   /**< 不响是合理的，需要人工确认。         */
} bsp_selftest_status_t;

/** @brief 自检报告的一行。 */
typedef struct {
    const char           *name;    /**< 人能读的设备名。 */
    bsp_selftest_status_t status;
    const char           *detail;  /**< 简短说明，永不为 NULL。 */
} bsp_selftest_result_t;

/** @brief bsp_selftest_run() 最多能产出多少条结果。
 *  刻意开得比当前的检查项数多，这样新加检查项不会悄悄把报告截断
 *  （数组满了之后 push() 就直接丢弃）。 */
#define BSP_SELFTEST_MAX_RESULTS  (32)

/**
 * @brief 跑完所有硬件检查，填进 @p out。
 *
 * 检查项：显示栈是否初始化、I2C 总线是否活着、每个预期的 I2C 设备、PSRAM、
 * flash、WiFi 和 BLE 射频能否拉起。会阻塞几百 ms。
 * bsp_display_start() 之后调用是安全的；同时会按 INFO 级别把报告打出来。
 *
 * @param[out] out    至少 @p max 项的数组
 * @param      max    @p out 的容量
 * @return 实际写入的结果条数。
 */
size_t bsp_selftest_run(bsp_selftest_result_t *out, size_t max);

/** @brief 状态对应的可读名字，给 UI / 日志用。 */
const char *bsp_selftest_status_str(bsp_selftest_status_t status);

/**
 * @brief 扫一遍整个 I2C 地址空间，把每个应答的地址打出来。
 *
 * 调试用：告诉你总线上实际挂着什么，而 bsp_selftest_run() 只检查板型配置里
 * 声明的那些地址。按 INFO 级别打日志；约耗时 1 s。
 *
 * @return 应答了的设备数。
 */
int bsp_i2c_scan(void);

#if CONFIG_EEBADGE_HAS_TOUCH
/**
 * @brief 直接经 I2C 轮询触摸控制器，把上报的每个点打出来。
 *
 * 自己读控制器的数据寄存器，不经过 esp_lcd_touch 和 LVGL，所以一旦读到点，
 * 就说明芯片、总线地址、复位线三者都是好的，剩下若还有问题只能怪 INT 引脚或
 * LVGL 输入链路。阻塞 @p seconds 秒，期间需要人去摸屏。
 *
 * @param seconds 轮询多久。
 * @return 报告到触摸的轮询次数；总线挂了返回 -1。
 */
int bsp_touch_monitor(int seconds);
#endif

/* ---------------------------------------------------------------------------
 * 挂在共用 I2C 总线上的外设，以及用户按键。
 *
 * 下面每个 bsp_*_init() 在没装该器件的板型上调用都是安全的：它返回
 * ESP_ERR_NOT_SUPPORTED，而不是编译不过，所以新板型不需要在应用代码里加
 * #ifdef。它们都会自己把共用总线拉起来，因此在 bsp_display_start() 之前调用
 * 也没问题。
 * ------------------------------------------------------------------------- */

/* ---- IMU（六轴加速度计 + 陀螺仪） ---- */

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
 * 先确认器件回的 WHO_AM_I 是预期值，再配置量程和输出数据率。板子没有把 IMU 的
 * 中断引脚接出来，所以只能轮询取样 —— 没有中断模式可选。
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

/* ---- RTC ---- */

/**
 * @brief 拉起 RTC，如果它里面的时间可信就采纳它。
 *
 * 「可信」的意思是：自上次有人写过它之后，芯片没有掉过电。掉过电时系统时钟不动，
 * 这次调用仍然返回 ESP_OK —— 时钟没设过是一块新板子的正常状态，不是故障。
 * 要区分这两种情况，用 bsp_rtc_is_valid()。
 *
 * 成功之后标准的 time() / localtime() 就能直接用，不需要再碰 BSP，因为 RTC 的值
 * 在这里就被推进系统时钟了。
 */
esp_err_t bsp_rtc_init(void);

/** @brief 直接读 RTC，绕过系统时钟。 */
esp_err_t bsp_rtc_get_time(struct tm *out);

/**
 * @brief 同时设置 RTC 和系统时钟。
 *
 * 同时把存下的时间标记为可信。芯片的「两位年份 + 世纪位」编码只装得下
 * 2000..2099 年，超出就是 ESP_ERR_INVALID_ARG。
 */
esp_err_t bsp_rtc_set_time(const struct tm *in);

/** @brief RTC 自上次被设置以来掉过电则为 false。 */
esp_err_t bsp_rtc_is_valid(bool *valid);

/* ---- 音频（codec + 功放） ---- */

/**
 * @brief 拉起 codec 和到它的 I2S 链路，只做输出通路。
 *
 * 功放保持静音；播放前要先调 bsp_audio_enable(true)。功放一开着就耗电，所以不隐式
 * 打开它。
 *
 * @param sample_rate_hz  比如 16000 或 44100
 * @param bits_per_sample 16 或 32
 * @param channels        1 或 2
 */
esp_err_t bsp_audio_init(uint32_t sample_rate_hz, uint8_t bits_per_sample, uint8_t channels);

/** @brief 打开或关闭功放。 */
esp_err_t bsp_audio_enable(bool enable);

/**
 * @brief 写 PCM 帧，阻塞直到入队。
 * @param data  交织排列的采样，格式同传给 bsp_audio_init() 的那套
 * @param len   @p data 的字节数
 */
esp_err_t bsp_audio_write(const void *data, size_t len);

/** @brief 设置输出音量，0..100。 */
esp_err_t bsp_audio_set_volume(int volume_percent);

/* ---- PMIC（电池 / 充电） ---- */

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

/**
 * @brief 给板子断电。成功时不会返回。
 *
 * 这是真的断电，不是睡眠：PMIC 会断开电池 FET，系统一直保持关闭，直到电源键或
 * 充电器把它唤醒。
 *
 * 这块板子上电源键只有 PMIC 读得到、固件读不到，所以除了插充电器，唯一开机方式就是
 * 按住它达到 bsp_pmic_set_key_timing() 设的开机门限。
 */
esp_err_t bsp_pmic_shutdown(void);

/* ---- 用户按键 ---- */

/**
 * @brief 哪个键。与板子无关的身份标识，永远不是引脚号。
 *
 * BSP_BUTTON_POWER 同时是 PMIC 的开机键：按住它会让 PMIC 在硬件层面断电，固件既不
 * 参与也无法拦。因此固件在它上面只可能看到短按 —— 见 BSP_BUTTON_EVENT_LONG_PRESS。
 */
typedef enum {
    BSP_BUTTON_USER = 0,   /**< 通用的那个键。          */
    BSP_BUTTON_POWER,      /**< 同时是 PMIC 的电源键。  */
    BSP_BUTTON_COUNT,
} bsp_button_id_t;

/**
 * @brief 键做了什么。
 *
 * 长按在越过门限的那一刻就上报，此时键还按着 —— 等到松手才报会让 UI 显得迟钝。因此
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

#ifdef __cplusplus
}
#endif
