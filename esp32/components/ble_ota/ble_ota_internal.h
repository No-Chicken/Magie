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
extern ble_ota_management_tx_state_t ble_ota_mgmt_tx;
extern ble_ota_sink_t ble_ota_sinks[BLE_OTA_TARGET_COUNT], *ble_ota_sink;
extern bool ble_ota_sink_valid[BLE_OTA_TARGET_COUNT];
extern bool ble_ota_enabled,ble_ota_port_stopped,ble_ota_host_running,ble_ota_host_deinitialized;
#if CONFIG_BT_CONTROLLER_ENABLED
extern bool ble_ota_controller_disabled;
#endif
extern bool ble_ota_host_synced,ble_ota_xfer_active;
extern uint16_t ble_ota_conn_handle,ble_ota_mgmt_val_handle;
extern ble_ota_management_t ble_ota_management;
extern tinyrt_mgmt_rx_t ble_ota_mgmt_rx;
extern int64_t ble_ota_pairing_until_us;
extern ble_ota_security_status_t ble_ota_security;
extern ble_addr_t ble_ota_owner;
extern bool ble_ota_owner_valid,ble_ota_recovering,ble_ota_recovery_cleared;
extern unsigned ble_ota_callbacks;
extern TaskHandle_t ble_ota_host_task_handle;
bool ble_ota_callback_enter(void);
void ble_ota_callback_leave(void);
esp_err_t ble_ota_management_tx_init(void);
esp_err_t ble_ota_management_tx_deinit(void);
void ble_ota_management_disconnect(void);
extern const struct ble_gatt_svc_def ble_ota_gatt_svcs[];
bool ble_ota_conn_authenticated(uint16_t conn);
extern const ble_uuid128_t ble_acc_service_uuid;
extern const struct ble_gatt_chr_def ble_acc_characteristics[];
void ble_acc_on_connection(uint16_t conn, bool up);
void ble_acc_gap_event(const struct ble_gap_event *event);

/* Host queue only: expire stalled transfers and negotiate connection parameters. */
void ble_ota_transfer_poll(void);
