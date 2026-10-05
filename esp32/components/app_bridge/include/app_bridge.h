/*
 * app_bridge：业务任务与 UI 共享的数据类型和通信接口，不依赖 LVGL 或 BSP。
 *
 * 1. UI 队列：按序传递不可合并的数据；当前无业务生产者或 UI 消费者。
 *    接入时由 LVGL 定时器消费，并明确队列满时的重试或丢弃策略。
 * 2. esp_event：广播离散状态变化；handler 在 event loop 任务执行，访问
 *    LVGL 前必须取得显示锁。
 * 3. 最新值快照：生产者覆盖发布，消费者按需读取，允许跳过中间采样。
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

/* ---------------- 通道 1：UI 数据队列 ----------------
 *
 * 用于业务 -> UI、消费者必须按顺序看到每一个值的数据。这是一个很窄的类别，值得严格
 * 对待，因为队列的代价恰好就是它的保证换来的：它会保存消费者还没赶上的值，所以一个
 * 落后的消费者读到的是越来越旧的数据。
 *
 * 判据是「内容会累积」：收到的一条消息、一行日志、一条聊天记录——第 N 项和第 N+1 项
 * 是两份不同的数据，不是同一个量的新版本，丢一个就少一份内容。持续测量的量（电量、
 * 传感器）该走快照通道；离散状态变化（充电器插入）该走事件总线。进度百分比看着像
 * 适合，其实通常不是——进度条从快照读同样平滑；只有每一步还要触发动作（每收到一个
 * 分片写一次 flash）时，队列才值这个代价。
 */

/**
 * UI 队列的预留消息类型，尚无业务 payload。
 * reserved 保证结构体非空；接入业务时须定义消息类型及对应 payload。
 */
typedef struct {
    int32_t reserved;
} app_ui_msg_t;

/** 投一条 UI 数据消息（业务侧）。不阻塞；满了就丢。 */
esp_err_t app_ui_post(const app_ui_msg_t *msg);

/**
 * 收一条 UI 数据消息（UI 侧，从 lv_timer 里调）。
 * @param ticks_to_wait  通常传 0，非阻塞排空。
 * @return 取到消息返回 ESP_OK，没有则 ESP_ERR_TIMEOUT。
 */
esp_err_t app_ui_receive(app_ui_msg_t *msg, uint32_t ticks_to_wait);

/* ---------------- 通道 2：esp_event 广播总线 ---------------- */

ESP_EVENT_DECLARE_BASE(APP_EVENTS);

/** 在 APP_EVENTS base 上投递的全系统事件 id。 */
typedef enum {
    APP_EVT_LANG_CHANGED = 1,   /*!< 界面语言已切换 */
    APP_EVT_LOW_BATTERY,        /*!< 电量跌过警告阈值 */
    /*!< 充电器插入或拔出。走广播而不是队列字段，因为这是离散状态变化，不是值的流：
         UI 想的是换一次图标，而不是每次轮询都被告知同一件事。
         payload 是 app_charging_t。 */
    APP_EVT_CHARGING_CHANGED,
    APP_EVT_SETTINGS_CHANGED,   /*!< 设置项被非 UI 来源改变 */
    APP_EVT_BUTTON_SHORT,       /*!< 用户键：单击，已确认不是双击 */
    APP_EVT_BUTTON_DOUBLE,      /*!< 用户键：窗口内按了两次 */
    APP_EVT_BUTTON_LONG,        /*!< 用户键：按住超过长按阈值 */
    /*!< 电源键被点了一下。单独一个 id 而不是上面两个的 payload，因为它的含义不同：
         被碰的是那个掌管关机的键。刻意没有长按变体——长按是 PMIC 在硬件里直接切电，
         固件根本看不到。 */
    APP_EVT_BUTTON_POWER,
    APP_EVT_SHAKE,              /*!< IMU 检测到一次有意的摇动 */
    /*!< 素材目录变了：蓝牙收完一个素材，或者设备端删掉一个。
         没有 payload —— 关心的页面本来就要重读整个目录（缓存按「第 n 张」索引，
         增删一个会让后面所有编号挪位），知道是哪一个也没用。
         由 svc_assets 在目录落盘之后投递。 */
    APP_EVT_ASSETS_CHANGED,
    APP_EVT_TEST_APPS,          /*!< Development console only; int action, ignored by production UI. */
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
} app_charging_t;

/** 投一个广播事件。handler 跑在默认 event loop 任务里。 */
esp_err_t app_event_post(app_event_id_t id, const void *data, size_t data_size);

/** 注册某个广播事件 id（或 ESP_EVENT_ANY_ID）的 handler。 */
esp_err_t app_event_handler_register(app_event_id_t id,
                                     esp_event_handler_t handler, void *arg);

/* ---------------- 通道 3：最新值快照 ----------------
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
 * 放这条通道而不是 UI 队列，因为只有最新值有意义：状态栏画的是「现在」，三次轮询前
 * 的百分比没有任何消费者想补看。
 *
 * 这里只有百分比。PMIC 其余的状态分得很干净：充电器插拔是离散变化
 * （APP_EVT_CHARGING_CHANGED），电池页想要的细节——毫伏、充电阶段——按需通过
 * svc_power_battery_get() 读，因为没人需要持续拿到它们。
 */
typedef struct {
    int      percent;       /*!< 0..100；-1 表示没装电池——只靠 USB 跑是一种
                                 合法状态。                                 */
    uint32_t timestamp_ms;  /*!< 读取时刻，开机以来的 ms。万一生产任务死了，
                                 消费者靠它能分辨新读数和陈旧读数。         */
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

/** 创建 UI 队列、快照锁和默认 esp_event loop。幂等。 */
esp_err_t app_bridge_init(void);

#ifdef __cplusplus
}
#endif
