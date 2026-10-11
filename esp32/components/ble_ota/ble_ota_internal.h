/* 组件内部接口，不属于公共 API。生命周期调用方必须串行。
 * 安全快照和 host 退出/恢复门沿用 ble_ota.c 的 security lock；传输和管理
 * 回复由唯一 host 队列访问。测试直接设置状态前必须保证对应 host 回调静止。 */
#pragma once
#include "ble_ota.h"
#include "tinyrt_transport.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
typedef struct {
    uint8_t payload[TINYRT_MGMT_MAX_MESSAGE];
    uint16_t conn, request_id, length, offset;
    uint8_t opcode;
    bool active;
    int64_t deadline_us, next_us;
} ble_ota_management_tx_state_t;
extern ble_ota_management_tx_state_t s_mgmt_tx;
extern ble_ota_sink_t s_sinks[BLE_OTA_TARGET_COUNT], *s_sink;
extern bool s_sink_valid[BLE_OTA_TARGET_COUNT];
extern bool s_enabled,s_port_stopped,s_host_running,s_host_deinitialized;
#if CONFIG_BT_CONTROLLER_ENABLED
extern bool s_controller_disabled;
#endif
extern bool s_host_synced,s_xfer_active;
extern uint16_t s_conn_handle,s_mgmt_val_handle;
extern ble_ota_management_t s_management;
extern tinyrt_mgmt_rx_t s_mgmt_rx;
extern int64_t s_pairing_until_us;
extern ble_ota_security_status_t s_security;
extern ble_addr_t s_owner;
extern bool s_owner_valid,s_recovering,s_recovery_cleared;
extern unsigned s_callbacks;
extern TaskHandle_t s_host_task_handle;
bool callback_enter(void);
void callback_leave(void);
esp_err_t management_tx_init(void);
esp_err_t management_tx_deinit(void);
void management_disconnect(void);
extern const struct ble_gatt_svc_def s_gatt_svcs[];
