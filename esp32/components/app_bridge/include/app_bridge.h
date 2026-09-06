/*
 * app_bridge —— 业务任务与 UI 之间的解耦层。
 *
 * 名字取自它的职责，而不是其中某一条通道：早先叫 app_events，那时它只有 esp_event
 * 一条总线，但下面三条通道里有两条根本不是事件。凡是 `app` 和 `ui` 都要认识的东西
 * 放这里，别的都不放。
 *
 * 三条通道，刻意分开（见 README）：
 *
 *  1. UI 数据队列 —— 业务 -> UI，每一个值都必须按顺序到达。生产者调 app_ui_post()，
 *     UI 侧在 LVGL 任务内部的 lv_timer 里排空，所以那边不需要取显示锁。目前没有
 *     生产者——什么该走这条通道，见通道自己那段说明。
 *
 *  2. esp_event 总线 —— 全系统广播（语言切换、按键、摇一摇……）。handler 跑在
 *     esp_event 的 loop 任务里，不是 LVGL 任务，所以碰 LVGL 的 handler 必须自己
 *     取显示锁。
 *
 *  3. 最新值快照 —— 持续变化、只有最新值有意义的数据。队列对这类数据是错的原语：
 *     50 Hz 的生产者会灌满一个 20 Hz 排空的 16 深队列，读者于是在处理积压而不是在
 *     反应当下。生产者覆盖写，读者需要时才读。这条通道上每个函数名里都带
 *     "snapshot"，所以调用点不会被误认为是向下调 svc（那是完全不同的事：svc 是 UI
 *     请求服务做事，这里是 UI 读 app 已经拿到的数据）。
 *
 * 本组件是叶子：只依赖 esp_event / freertos，从不碰 LVGL 和 BSP，所以它上面的任何
 * 层都不会因此形成依赖环。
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
 * 业务任务推给 UI 的数据。
 *
 * 目前没有生产者。电量曾是唯一的成员，后来搬去了快照通道，这条通道就没东西可载了——
 * 保留它是因为它服务的那类数据是真实存在的（见上），第一个用到的场景不该再重建一遍
 * 管道。
 *
 * reserved 成员存在的唯一原因是 C 不允许空结构体。第一个真实的生产者应该删掉它，
 * 同时把这里改成带 tag 的 union —— { msg_type; union { ... }; } —— 好让消费者知道
 * 这次哪个字段有效。只有一个成员时这个 tag 是纯开销；有两个时它就是「正确的消费者」
 * 和「靠猜的消费者」之间的差别。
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
 *
 * 命名：这里所有函数都是 app_snapshot_*，调用点读起来就是「取 app 手上的最新值」，
 * 不会和 svc_* 混淆——后者是 UI 请求服务做事（而且可能会摸到硬件）。
 *
 * 读很便宜——一把互斥量只锁一次结构体拷贝，没有总线流量——所以逐帧的 LVGL 定时器
 * 可以随便调。这正是它的意义：生产任务已经付过一次 I2C 的代价，所有消费者共享它。
 *
 * 这里每个函数取锁都带一个很短的超时，超时就返回 ESP_ERR_TIMEOUT 而不是继续等，
 * 所以 LVGL 任务里的读者永远不可能卡住屏幕。真的碰到这个超时，意味着有会阻塞的
 * 东西混进了临界区（见 app_bridge.c）；它不是预期结果，调用方按「这次没有新值」
 * 处理即可。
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
