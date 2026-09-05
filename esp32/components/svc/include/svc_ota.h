/*
 * svc_ota —— 固件升级的所有者。
 *
 * 归 svc 而不是 app 或 bsp，按根 README 的 R3（「真值在谁手里」）：
 *  - 不是 app：升级有横跨重启的持久状态（哪个槽是待验证的、要不要回滚），
 *    而 app 的规矩是「只搬运，不持有」。
 *  - 不是 bsp：esp_ota_* 操作的是分区，不是引脚；BLE 射频和 WiFi 共用天线，
 *    自己没有引脚。把一个带状态机的业务流程塞到 BSP 边界以下会把分层倒过来。
 *
 * 依赖方向：svc_ota -> ble_ota（单向）。BLE 那一侧收到的字节通过 sink 回调交回来，
 * 所以 ble_ota 不知道 flash 的存在，也就不会成环（理由见 ble_ota.h 顶部）。
 *
 * ── 进度为什么不走 app_ui_post ─────────────────────────────────────────────
 * 根 README 的 TODO 一节曾建议进度走通道 1（数据队列）。按 app_bridge.h 里那条
 * 更细的判据（「只有每一步还要触发动作时，队列才值这个代价」）重新判断，结论是
 * 不该走：每收一个分片要做的动作（写 flash）发生在**本模块**里，UI 不参与，所以
 * UI 不需要看到每一个中间值——进度条从「最新值」读同样平滑。
 *
 * 于是这里给的是 svc_ota_status_get()：纯内存读，OTA 页自己挂 lv_timer 轮询。
 * 这不违反 R4.1（「UI 不许 poll svc 来拿会自己变的数据」）——那条禁的是**把 I2C
 * 读搬进 LVGL 任务**，而本函数只拷一个结构体，不碰任何总线。
 *
 * 附带的好处是 app_bridge / app_ui_msg_t / R4.4 全都不用动。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 升级流程当前处在哪一步。 */
typedef enum {
    SVC_OTA_STATE_IDLE = 0,   /*!< 空闲：BLE 没开，或开着但没人在传 */
    SVC_OTA_STATE_WAITING,    /*!< BLE 在广播/已连接，等对端发 START */
    SVC_OTA_STATE_RECEIVING,  /*!< 正在收并写入备用槽 */
    SVC_OTA_STATE_SUCCESS,    /*!< 已校验并切换启动分区，等重启 */
    SVC_OTA_STATE_FAILED,     /*!< 本次失败，err 里是原因；可以重新开始 */
} svc_ota_state_t;

/**
 * 给 UI 画进度用的快照。
 *
 * 刻意不暴露 esp_ota_handle_t 或分区指针：UI 要的是「画到哪」，不是「写到哪」。
 */
typedef struct {
    svc_ota_state_t state;
    int64_t started_us;     /*!< 本次 START 单调时间戳；0 = 从未开始 */
    uint32_t  received;     /*!< 已写入的字节数 */
    uint32_t  total;        /*!< 对端声明的总字节数；0 = 未知（此时只能显示已收字节
                                 数，不能显示百分比） */
    bool      connected;    /*!< 当前有对端连着 */
    esp_err_t err;          /*!< state == FAILED 时的原因，否则 ESP_OK */
} svc_ota_status_t;

/**
 * @brief 确认本次启动有效，取消回滚。幂等。
 *
 * **必须在开机流程里调用，且必须在确认系统真的能用之后。** 这是回滚机制的另一半：
 * CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE 开着时，OTA 之后第一次启动的镜像状态是
 * PENDING_VERIFY，如果没人调这个函数就重启（或看门狗咬了、掉电了），bootloader
 * 下次会回到旧槽。
 *
 * 因此调用点的选择就是「什么算启动成功」的定义。本工程放在 svc_init() 里，也就是
 * 显示栈起来之后 —— 屏幕能亮是这块板子最基本的可用性判据，一个刷进去黑屏的固件
 * 应该被回滚掉。
 *
 * 非 OTA 启动（首次烧录、正常重启）时什么也不做，不是错误。
 */
esp_err_t svc_ota_mark_valid(void);

/**
 * @brief 打开 BLE 升级通道：拉起协议栈并开始广播。
 *
 * 幂等。射频和大约 150-250 KB 的 RAM 在此之后才被占用，所以刻意不在开机时调用 ——
 * 挂坠大部分时间不需要 BLE。
 *
 * 打开期间会持续广播直到 svc_ota_disable()，即使中间传输失败过。
 */
esp_err_t svc_ota_enable(void);

/**
 * @brief 关闭 BLE 升级通道，把射频和 RAM 还回去。幂等。
 *
 * 传输进行中调用会作废本次传输（写进备用槽的半个固件不会被启用，因为启动分区
 * 只在校验通过后才切换）。
 *
 * 已经切到 SUCCESS 之后调用是安全的：启动分区已经切好了，重启即生效。
 */
esp_err_t svc_ota_disable(void);

/**
 * @brief 读当前状态。纯内存读（带互斥），可从 LVGL 定时器里每帧调。
 *
 * @return ESP_OK；@p out 为 NULL 时 ESP_ERR_INVALID_ARG。svc_ota 未初始化时
 *         返回一个 IDLE 状态而不是错误 —— 调用方是页面绘制代码，它需要一个能
 *         直接用的值。
 */
esp_err_t svc_ota_status_get(svc_ota_status_t *out);

/**
 * @brief 重启进入新固件。不返回。
 *
 * 只有 state == SUCCESS 时才该调；其它状态下调用会拒绝并返回
 * ESP_ERR_INVALID_STATE（重启一个没升级完的设备只是白重启一次）。
 */
esp_err_t svc_ota_reboot(void);

#ifdef __cplusplus
}
#endif
