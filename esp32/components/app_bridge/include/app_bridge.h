/*
 * app_bridge：业务任务与 UI 共享的数据类型和通信接口，不依赖 LVGL 或 BSP。
 *
 * - 事件总线（esp_event）：广播离散状态变化；handler 在 event loop 任务执行，
 *   访问 LVGL 前必须取得显示锁。
 * - 最新值快照：生产者覆盖发布，消费者按需读取，允许跳过中间采样。
 * 需要按序、不可丢的数据流时再加队列，不预留空通道。
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_event.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------- 事件总线（esp_event） ---------------- */

ESP_EVENT_DECLARE_BASE(APP_EVENTS);

/* KEY1 与 POWER 共用手势阈值。POWER 的长按只用于排除误触。 */
#define APP_BUTTON_LONG_PRESS_MS    1000
#define APP_BUTTON_DOUBLE_CLICK_MS  300

/** 在 APP_EVENTS base 上投递的全系统事件 id。 */
typedef enum {
    APP_EVT_LANG_CHANGED = 1,   /*!< 界面语言已切换 */
    APP_EVT_LOW_BATTERY,        /*!< 电量跌过警告阈值 */
    /*!< 充电器插入或拔出。走广播，因为这是离散状态变化，不是值的流：
         UI 想的是换一次图标，而不是每次轮询都被告知同一件事。
         payload 是 app_charging_t。 */
    APP_EVT_CHARGING_CHANGED,
    APP_EVT_SETTINGS_CHANGED,   /*!< 设置项被非 UI 来源改变 */
    APP_EVT_BUTTON_SHORT,       /*!< 用户键：单击，已确认不是双击 */
    APP_EVT_BUTTON_DOUBLE,      /*!< 用户键：窗口内按了两次 */
    APP_EVT_BUTTON_LONG,        /*!< 用户键：按住超过长按阈值 */
    /*!< 电源键松开，立即刷新活动计时，不等待轻应用的双击窗口。 */
    APP_EVT_BUTTON_POWER,
    APP_EVT_SHAKE,              /*!< IMU 检测到一次有意的摇动 */
    /*!< 素材目录变更：BLE / USB 收完素材、删除单项或清空目录。
         没有 payload —— 关心的页面本来就要重读整个目录（缓存按「第 n 张」索引，
         增删一个会让后面所有编号挪位），知道是哪一个也没用。
         由 svc_assets 在目录落盘之后投递。 */
    APP_EVT_ASSETS_CHANGED,
    APP_EVT_APP_FRAME_READY,    /*!< Coalesced wakeup; frame storage remains in app_frame. */
    APP_EVT_POWER_MODE_CHANGED, /*!< 无 payload；采集任务读取 svc_power 的模式快照。 */
} app_event_id_t;

/**
 * APP_EVT_CHARGING_CHANGED 的 payload。
 *
 * 直接带上状态，而不是让 handler 再去问一次，这样一个只想换图标的 UI 完全不需要
 * 接触电源服务。
 */
typedef struct {
    bool usb_present;   /*!< 充电器插着                                   */
    bool charging;      /*!< 正在充电——充满后变 false，所以和 usb_present
                             不是同一个问题                               */
    bool full;          /*!< PMIC 报告已充满。charging 为假不等于充满：
                             过温、故障停充时也是假                       */
} app_charging_t;

/** 投一个广播事件。handler 跑在默认 event loop 任务里。 */
esp_err_t app_event_post(app_event_id_t id, const void *data, size_t data_size);

/** 注册某个广播事件 id（或 ESP_EVENT_ANY_ID）的 handler。 */
esp_err_t app_event_handler_register(app_event_id_t id,
                                     esp_event_handler_t handler, void *arg);

/* ---------------- 最新值快照 ----------------
 * app_snapshot_* 只复制内存，不访问硬件总线，可由 LVGL 定时器读取。
 * 互斥等待有超时；ESP_ERR_TIMEOUT 表示本轮未取得数据，消费者可沿用旧值。
 * 持锁区只允许结构体拷贝，不得执行阻塞操作或获取显示锁。
 */

/**
 * 最新一次运动采样，坐标系与屏幕一致。
 *
 * 刻意不复用 BSP 的 bsp_imu_data_t：本组件不允许依赖 BSP，而且消费者想知道的是
 * 「哪边是下」而不是原始轴向数据。陀螺仪透传过来是因为游戏可能要用角速度，芯片温度
 * 则丢掉——BSP 之上没人要它。
 */
typedef struct {
    float    accel_x, accel_y, accel_z;  /*!< 加速度，单位 g。               */
    float    gyro_x,  gyro_y,  gyro_z;   /*!< 角速度，单位 度/秒。           */
    uint32_t timestamp_ms;               /*!< 采样时刻，开机以来的 ms。      */
} app_motion_t;

/**
 * 发布最新的运动采样，覆盖掉原来那个（生产者）。
 *
 * 不会因为没有空间而失败——这就是这条通道的意义。按传感器的轮询频率调即可。
 * 取快照锁的时长只是一次结构体拷贝；返回 ESP_ERR_TIMEOUT 说明有读者占锁太久，
 * 此时丢掉这个采样是正确的反应（下一个采样只有一个轮询周期之远）。
 */
esp_err_t app_snapshot_motion_publish(const app_motion_t *sample);

/**
 * 读最新的运动采样（消费者，比如游戏的 LVGL 定时器）。
 *
 * @return ESP_OK；还没有人发布过则返回 ESP_ERR_NOT_FOUND——在 IMU 任务的第一个
 *         采样落地之前这是正常状态，调用方应当理解为「还没有数据」而不是故障。
 *         ESP_ERR_TIMEOUT 时 @p out 不被修改，继续画上一个值就好。
 */
esp_err_t app_snapshot_motion_get(app_motion_t *out);

/**
 * 最新的电量读数。
 *
 * 用快照是因为只有最新值有意义：状态栏画的是「现在」，三次轮询前的百分比没有
 * 消费者想补看。
 *
 * task_pmic 发布百分比、电压（mV）、充电中和已充满标志以及采样时间。
 * 充电器插拔等变化另发 APP_EVT_CHARGING_CHANGED。需要详细充电阶段时，
 * 可按需调用 svc_power_battery_get() 读取 PMIC。
 */
typedef struct {
    int      percent;       /*!< 0..100；-1 表示没装电池——只靠 USB 跑是一种
                                 合法状态。                                 */
    uint32_t timestamp_ms;  /*!< 读取时刻，开机以来的 ms。万一生产任务死了，
                                 消费者靠它能分辨新读数和陈旧读数。         */
    int millivolts;
    bool charging,full;
} app_battery_t;

/** 发布最新的电量读数，覆盖掉上一个（生产者）。 */
esp_err_t app_snapshot_battery_publish(const app_battery_t *sample);

/**
 * 读最新的电量读数（消费者）。
 *
 * @return ESP_OK；PMIC 任务的第一次读数之前返回 ESP_ERR_NOT_FOUND——开机头几秒
 *         属正常，不是故障。这段窗口里 UI 应当什么都不画，而不是画 0%。
 *         ESP_ERR_TIMEOUT 时 @p out 不被修改，继续画上一个值就好。
 */
esp_err_t app_snapshot_battery_get(app_battery_t *out);

/* ---------------- 生命周期 ---------------- */

/** 创建快照锁和默认 esp_event loop。幂等。 */
esp_err_t app_bridge_init(void);

#ifdef __cplusplus
}
#endif
