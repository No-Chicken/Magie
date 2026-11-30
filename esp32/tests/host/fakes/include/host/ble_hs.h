#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define NIMBLE_BLE_SM 1
#define MYNEWT_VAL(x) 3
#define BLE_HS_EAGAIN 1
#define BLE_HS_EALREADY 2
#define BLE_HS_ENOMEM 6
#define BLE_HS_ENOTCONN 7
#define BLE_HS_EBUSY 15
#define BLE_HS_ESTORE_CAP 20
#define BLE_HS_CONN_HANDLE_NONE 0xffff
#define BLE_HS_FOREVER INT32_MAX
#define BLE_ERR_REM_USER_CONN_TERM 0x13
#define BLE_ATT_ERR_WRITE_NOT_PERMITTED 3
#define BLE_ATT_ERR_REQ_NOT_SUPPORTED 6
#define BLE_ATT_ERR_UNLIKELY 14
#define BLE_ATT_ERR_INSUFFICIENT_AUTHEN 5
#define BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN 13
#define BLE_ATT_ERR_INSUFFICIENT_RES 17
#define BLE_GATT_ACCESS_OP_WRITE_CHR 1
#define BLE_GATT_SVC_TYPE_PRIMARY 1
#define BLE_GATT_CHR_F_WRITE 1
#define BLE_GATT_CHR_F_NOTIFY 2
#define BLE_GATT_CHR_F_WRITE_ENC 4
#define BLE_GATT_CHR_F_WRITE_AUTHEN 8
#define BLE_GATT_CHR_F_WRITE_NO_RSP 16
#define BLE_HS_IO_DISPLAY_ONLY 0
#define BLE_HS_ADV_F_DISC_GEN 1
#define BLE_HS_ADV_F_BREDR_UNSUP 2
#define BLE_GAP_CONN_MODE_UND 0
#define BLE_GAP_DISC_MODE_GEN 0
#define BLE_GAP_LE_PHY_2M_MASK 2
#define BLE_GAP_LE_PHY_CODED_ANY 0
#define BLE_GAP_REPEAT_PAIRING_IGNORE 0
#define BLE_GAP_EVENT_CONNECT 1
#define BLE_GAP_EVENT_PASSKEY_ACTION 2
#define BLE_GAP_EVENT_REPEAT_PAIRING 3
#define BLE_GAP_EVENT_ENC_CHANGE 4
#define BLE_GAP_EVENT_PARING_COMPLETE 5
#define BLE_GAP_EVENT_CONN_UPDATE 6
#define BLE_GAP_EVENT_PHY_UPDATE_COMPLETE 7
#define BLE_GAP_EVENT_DISCONNECT 8
#define BLE_GAP_EVENT_SUBSCRIBE 11
#define BLE_GAP_EVENT_MTU 9
#define BLE_GAP_EVENT_ADV_COMPLETE 10
typedef struct { uint8_t type,val[6]; } ble_addr_t;
int ble_addr_cmp(const ble_addr_t *,const ble_addr_t *);
typedef struct { uint8_t type; } ble_uuid_t;
typedef struct { ble_uuid_t u; uint8_t value[16]; } ble_uuid128_t;
#define BLE_UUID128_INIT(...) { {128}, {__VA_ARGS__} }
struct os_mbuf { uint8_t data[512];uint16_t size;uint8_t *om_data;uint16_t om_len;struct { struct os_mbuf *sle_next; } om_next; };
#define SLIST_NEXT(p,f) ((p)->f.sle_next)
struct ble_gatt_access_ctxt { uint8_t op;struct os_mbuf *om; };
typedef int ble_gatt_access_fn(uint16_t,uint16_t,struct ble_gatt_access_ctxt *,void *);
struct ble_gatt_chr_def { const ble_uuid_t *uuid;ble_gatt_access_fn *access_cb;uint16_t flags;uint16_t *val_handle;void *arg; };
struct ble_gatt_svc_def { uint8_t type;const ble_uuid_t *uuid;const struct ble_gatt_chr_def *characteristics; };
struct ble_gap_conn_desc { ble_addr_t peer_id_addr;struct { uint8_t encrypted,authenticated,bonded,key_size; } sec_state;uint16_t conn_itvl,conn_latency,supervision_timeout; };
struct ble_gap_event { int type;struct {int status;uint16_t conn_handle;} connect,enc_change,pairing_complete,conn_update;struct {uint16_t conn_handle;struct {uint8_t action;} params;} passkey;struct {int status;uint8_t tx_phy,rx_phy;} phy_updated;struct {uint16_t conn_handle,attr_handle;uint8_t cur_notify;} subscribe;struct {int reason;} disconnect;struct {uint16_t value;} mtu; };
typedef int ble_gap_event_fn(struct ble_gap_event *,void *);
struct ble_gap_upd_params { uint16_t itvl_min,itvl_max,latency,supervision_timeout,min_ce_len,max_ce_len; };
struct ble_gap_adv_params { uint8_t conn_mode,disc_mode; };
struct ble_hs_adv_fields { uint8_t flags,*name,name_len,name_is_complete;const ble_uuid128_t *uuids128;uint8_t num_uuids128,uuids128_is_complete; };
struct ble_store_status_event { int unused; };
struct ble_hs_cfg { void (*reset_cb)(int);void (*sync_cb)(void);int (*store_status_cb)(struct ble_store_status_event *,void *);int sm_io_cap,sm_bonding,sm_mitm,sm_sc,sm_sc_only,sm_sec_lvl,sm_our_key_dist,sm_their_key_dist; };
extern struct ble_hs_cfg ble_hs_cfg;
int ble_gatts_count_cfg(const struct ble_gatt_svc_def *);
int ble_gatts_add_svcs(const struct ble_gatt_svc_def *);
struct os_mbuf *ble_hs_mbuf_from_flat(const void *,uint16_t);
int ble_hs_mbuf_to_flat(struct os_mbuf *,void *,uint16_t,uint16_t *);
int ble_gatts_notify_custom(uint16_t,uint16_t,struct os_mbuf *);
uint16_t ble_att_mtu(uint16_t);
int ble_gap_conn_find(uint16_t,struct ble_gap_conn_desc *);
int ble_gap_terminate(uint16_t,int);
int ble_gap_adv_stop(void);
int ble_gap_adv_set_fields(const struct ble_hs_adv_fields *);
int ble_gap_adv_start(uint8_t,const ble_addr_t *,int32_t,const struct ble_gap_adv_params *,ble_gap_event_fn *,void *);
int ble_gap_security_initiate(uint16_t);
int ble_gap_update_params(uint16_t,const struct ble_gap_upd_params *);
int ble_gap_set_prefered_le_phy(uint16_t,uint8_t,uint8_t,uint16_t);
int ble_hs_id_infer_auto(int,uint8_t *);
#ifdef MAGIE_BLE_HIL
#define BLE_OWN_ADDR_RANDOM 1
int ble_hs_id_set_rnd(const uint8_t *);
#endif
int ble_hs_id_copy_addr(uint8_t,uint8_t *,int *);
int ble_hs_util_ensure_addr(int);
