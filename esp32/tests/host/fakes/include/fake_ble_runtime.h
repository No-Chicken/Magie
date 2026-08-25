#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "esp_err.h"

typedef struct {
    uint8_t type;
} ble_uuid_t;

typedef struct {
    ble_uuid_t u;
    uint8_t value[16];
} ble_uuid128_t;

#define BLE_UUID128_INIT(...) \
    {.u = {.type = 128U}, .value = {__VA_ARGS__}}

typedef struct {
    uint8_t type;
    uint8_t val[6];
} ble_addr_t;

#define BLE_ADDR_PUBLIC 0
#define BLE_ADDR_RANDOM 1

static inline int ble_addr_cmp(
    const ble_addr_t *left, const ble_addr_t *right)
{
    return left->type != right->type
               ? (int)left->type - (int)right->type
               : memcmp(left->val, right->val, sizeof(left->val));
}

struct ble_gap_sec_state {
    uint8_t encrypted;
    uint8_t authenticated;
    uint8_t bonded;
};

struct ble_gap_conn_desc {
    uint16_t conn_handle;
    ble_addr_t peer_id_addr;
    struct ble_gap_sec_state sec_state;
};

struct ble_gap_event {
    int type;
    union {
        struct {
            int status;
            uint16_t conn_handle;
        } connect;
        struct {
            int status;
            uint16_t conn_handle;
        } enc_change;
        struct {
            struct ble_gap_conn_desc conn;
        } disconnect;
        struct {
            uint16_t conn_handle;
            uint16_t attr_handle;
            uint8_t cur_notify;
        } subscribe;
        struct {
            uint16_t conn_handle;
            struct {
                uint8_t action;
            } params;
        } passkey;
        struct {
            uint16_t conn_handle;
            ble_addr_t peer_id_addr;
        } identity_resolved;
        struct {
            uint16_t conn_handle;
        } repeat_pairing;
        struct {
            int status;
            uint16_t conn_handle;
            uint8_t tx_phy;
            uint8_t rx_phy;
        } phy_updated;
    };
};

typedef int (*ble_gap_event_fn)(struct ble_gap_event *event, void *arg);

struct os_mbuf {
    uint8_t bytes[1024];
    uint16_t length;
};

struct ble_gatt_access_ctxt {
    uint8_t op;
    struct os_mbuf *om;
};

struct ble_gatt_chr_def {
    const ble_uuid_t *uuid;
    int (*access_cb)(uint16_t, uint16_t,
                     struct ble_gatt_access_ctxt *, void *);
    void *arg;
    uint16_t flags;
    uint16_t *val_handle;
};

typedef struct {
    const ble_uuid_t *uuid;
    int (*access_cb)(uint16_t, uint16_t,
                     struct ble_gatt_access_ctxt *, void *);
    void *arg;
    uint16_t flags;
    uint16_t declaration_handle;
    uint16_t value_handle;
    uint16_t cccd_handle;
    uint8_t uuid_suffix;
} fake_ble_registered_characteristic_t;

struct ble_gatt_svc_def {
    uint8_t type;
    const ble_uuid_t *uuid;
    const struct ble_gatt_chr_def *characteristics;
};

struct ble_gatt_register_ctxt {
    uint8_t op;
    struct {
        const struct ble_gatt_chr_def *chr_def;
        uint16_t def_handle;
        uint16_t val_handle;
    } chr;
};

struct ble_hs_adv_fields {
    uint8_t flags;
    const uint8_t *name;
    uint8_t name_len;
    uint8_t name_is_complete;
    ble_uuid128_t *uuids128;
    uint8_t num_uuids128;
    uint8_t uuids128_is_complete;
};

struct ble_gap_adv_params {
    uint8_t conn_mode;
    uint8_t disc_mode;
};

struct ble_sm_io {
    uint8_t action;
    uint32_t passkey;
};

struct ble_hs_cfg_struct {
    void (*reset_cb)(int reason);
    void (*sync_cb)(void);
    void (*gatts_register_cb)(struct ble_gatt_register_ctxt *, void *);
    void *gatts_register_arg;
    int (*store_status_cb)(int, void *);
    uint8_t sm_io_cap;
    uint8_t sm_bonding;
    uint8_t sm_mitm;
    uint8_t sm_sc;
    uint8_t sm_our_key_dist;
    uint8_t sm_their_key_dist;
};

extern struct ble_hs_cfg_struct ble_hs_cfg;

#define BLE_GAP_EVENT_CONNECT 1
#define BLE_GAP_EVENT_ENC_CHANGE 2
#define BLE_GAP_EVENT_DISCONNECT 3
#define BLE_GAP_EVENT_SUBSCRIBE 4
#define BLE_GAP_EVENT_PASSKEY_ACTION 5
#define BLE_GAP_EVENT_REPEAT_PAIRING 6
#define BLE_GAP_EVENT_IDENTITY_RESOLVED 7
#define BLE_GAP_EVENT_PHY_UPDATE_COMPLETE 8
#define BLE_GAP_REPEAT_PAIRING_IGNORE 7
#define BLE_GAP_REPEAT_PAIRING_RETRY 8
#define BLE_GAP_CONN_MODE_UND 1
#define BLE_GAP_DISC_MODE_GEN 1
#define BLE_HS_ADV_F_DISC_GEN 0x02
#define BLE_HS_ADV_F_BREDR_UNSUP 0x04
#define BLE_HS_CONN_HANDLE_NONE UINT16_C(0xffff)
#define BLE_HS_FOREVER INT32_C(0x7fffffff)
#define BLE_HS_EALREADY 2
#define BLE_HS_ENOTCONN 3
#define BLE_HS_EAUTHOR 4
#define BLE_HS_ENOMEM 5
#define BLE_HS_EINVAL 6
#define BLE_HS_IO_DISPLAY_ONLY 1
#define BLE_ERR_REM_USER_CONN_TERM 0x13
#define BLE_SM_IOACT_DISP 1
#define BLE_SM_PAIR_KEY_DIST_ENC 1
#define BLE_SM_PAIR_KEY_DIST_ID 2
#define BLE_GAP_LE_PHY_2M_MASK 0x02
#define BLE_GAP_LE_PHY_CODED_ANY 0
#define BLE_GATT_ACCESS_OP_READ_CHR 1
#define BLE_GATT_ACCESS_OP_WRITE_CHR 2
#define BLE_GATT_CHR_F_READ 0x0001
#define BLE_GATT_CHR_F_NOTIFY 0x0002
#define BLE_GATT_CHR_F_READ_ENC 0x0004
#define BLE_GATT_CHR_F_READ_AUTHEN 0x0008
#define BLE_GATT_CHR_F_WRITE 0x0010
#define BLE_GATT_CHR_F_INDICATE 0x0020
#define BLE_GATT_CHR_F_WRITE_ENC 0x0040
#define BLE_GATT_CHR_F_WRITE_AUTHEN 0x0080
#define BLE_GATT_CHR_F_WRITE_NO_RSP 0x0100
#define BLE_GATT_REGISTER_OP_CHR 1
#define BLE_GATT_SVC_TYPE_PRIMARY 1
#define BLE_ATT_ERR_UNLIKELY 1
#define BLE_ATT_ERR_INSUFFICIENT_RES 2
#define BLE_ATT_ERR_INSUFFICIENT_AUTHEN 3
#define BLE_ATT_ERR_INSUFFICIENT_AUTHOR 4
#define BLE_ATT_ERR_REQ_NOT_SUPPORTED 5
#define BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN 6
#define OS_MBUF_PKTLEN(mbuf) ((mbuf)->length)
#define CONFIG_BT_NIMBLE_MAX_BONDS 2
#define CONFIG_BT_NIMBLE_MAX_CONNECTIONS 1

#define BLE_STORE_OBJ_TYPE_OUR_SEC 1
#define BLE_STORE_OBJ_TYPE_PEER_SEC 2

struct ble_store_key_sec {
    ble_addr_t peer_addr;
    uint8_t idx;
};

struct ble_store_value_sec {
    ble_addr_t peer_addr;
    uint16_t bond_count;
    uint8_t key_size;
    uint16_t ediv;
    uint64_t rand_num;
    uint8_t ltk[16];
    uint8_t ltk_present;
    uint8_t irk[16];
    uint8_t irk_present;
    uint8_t csrk[16];
    uint8_t csrk_present;
    uint32_t sign_counter;
    unsigned authenticated;
    uint8_t sc;
};

union ble_store_value {
    struct ble_store_value_sec sec;
};

typedef int ble_store_iterator_fn(
    int object_type, union ble_store_value *value, void *cookie);

int ble_uuid_cmp(const ble_uuid_t *left, const ble_uuid_t *right);
int ble_gap_adv_set_fields(const struct ble_hs_adv_fields *fields);
int ble_gap_adv_start(uint8_t own_addr_type, const ble_addr_t *direct_addr,
                      int32_t duration, const struct ble_gap_adv_params *params,
                      ble_gap_event_fn callback, void *arg);
int ble_gap_adv_stop(void);
int ble_gap_security_initiate(uint16_t connection_handle);
int ble_gap_set_event_cb(uint16_t connection_handle,
                         ble_gap_event_fn callback, void *arg);
int ble_gap_set_prefered_le_phy(
    uint16_t connection_handle, uint8_t tx_phys_mask,
    uint8_t rx_phys_mask, uint16_t phy_options);
int ble_gap_terminate(uint16_t connection_handle, uint8_t reason);
int ble_gap_conn_find(uint16_t connection_handle,
                      struct ble_gap_conn_desc *descriptor);
int ble_sm_inject_io(uint16_t connection_handle,
                     const struct ble_sm_io *input);
int ble_att_set_preferred_mtu(uint16_t mtu);
int ble_gatts_count_cfg(const struct ble_gatt_svc_def *services);
int ble_gatts_add_svcs(const struct ble_gatt_svc_def *services);
int ble_gatts_notify_custom(uint16_t connection_handle,
                            uint16_t value_handle, struct os_mbuf *packet);
int ble_svc_gap_device_name_set(const char *name);
int ble_hs_id_infer_auto(int privacy, uint8_t *own_addr_type);
struct os_mbuf *ble_hs_mbuf_from_flat(const void *bytes, uint16_t length);
int ble_hs_mbuf_to_flat(const struct os_mbuf *packet, void *bytes,
                        uint16_t maximum, uint16_t *length);
int os_mbuf_append(struct os_mbuf *packet, const void *bytes, uint16_t length);
int nimble_port_init(void);
int nimble_port_deinit(void);
int nimble_port_stop(void);
void nimble_port_run(void);
void nimble_port_freertos_init(void (*task)(void *));
void nimble_port_freertos_deinit(void);
int ble_store_clear(void);
int ble_store_read_our_sec(
    const struct ble_store_key_sec *key,
    struct ble_store_value_sec *value);
int ble_store_write_our_sec(
    const struct ble_store_value_sec *value);
int ble_store_read_peer_sec(
    const struct ble_store_key_sec *key,
    struct ble_store_value_sec *value);
int ble_store_write_peer_sec(
    const struct ble_store_value_sec *value);
int ble_store_iterate(
    int object_type, ble_store_iterator_fn *callback, void *cookie);
int ble_store_util_delete_peer(const ble_addr_t *peer);
void ble_store_config_init(void);
int ble_store_util_status_rr(int object_type, void *object);

void fake_ble_reset(void);
void fake_ble_set_time_us(int64_t time_us);
void fake_ble_hook_next_time_read(
    void (*hook)(void *ctx), void *ctx);
void fake_ble_set_connection(uint16_t handle, uint8_t address_type,
                             const uint8_t address[6], bool secure);
void fake_ble_emit_connect(uint16_t handle);
void fake_ble_emit_encryption_change(uint16_t handle, int status);
void fake_ble_emit_disconnect(uint16_t handle);
void fake_ble_disconnect_before_next_terminate(void);
void fake_ble_disconnect_during_next_terminate(void);
void fake_ble_fail_next_terminates(int result, size_t count);
void fake_ble_hook_next_terminate(
    void (*hook)(void *ctx), void *ctx);
size_t fake_ble_terminate_calls(void);
size_t fake_ble_phy_request_calls(void);
bool fake_ble_pending_disconnect(void);
void fake_ble_emit_pending_disconnect(void);
void fake_ble_emit_subscribe(uint16_t handle, uint16_t value_handle,
                             bool notify);
void fake_ble_fail_next_queue_send(
    void (*hook)(void *ctx), void *ctx);
size_t fake_ble_queue_send_failure_hook_calls(void);
void fake_ble_hook_next_queue_send_success(
    void (*hook)(void *ctx), void *ctx);
size_t fake_ble_queue_send_success_hook_calls(void);
void fake_ble_hook_next_queue_receive_success(
    void (*hook)(void *ctx), void *ctx);
void fake_ble_hook_next_conn_find_success(
    void (*hook)(void *ctx), void *ctx);
void fake_ble_hook_next_adv_start_before_publish(
    void (*hook)(void *ctx), void *ctx);
void fake_ble_hook_next_adv_start_after_publish(
    void (*hook)(void *ctx), void *ctx);
void fake_ble_fail_next_adv_stops(int result, size_t count);
size_t fake_ble_adv_stop_calls(void);
bool fake_ble_advertising_active(void);
void fake_ble_set_advertising_active(bool active);
const fake_ble_registered_characteristic_t *
fake_ble_registered_characteristic(uint8_t uuid_suffix);
size_t fake_ble_notification_count(void);
uint16_t fake_ble_last_notification_handle(void);
size_t fake_ble_last_notification_length(void);
const uint8_t *fake_ble_last_notification_bytes(void);
