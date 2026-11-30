#include "ble_acc.h"
#include "acc_frame.h"
#include "acc_wipe.h"
#include "ble_ota_internal.h"
#include "ble_pairing_store.h"
#include "ble_security_policy.h"

enum { MTU_MIN = ACC_FRAME_MAX + 3 };
const ble_uuid128_t ble_acc_service_uuid = BLE_UUID128_INIT(BLE_ACC_SVC_UUID128);
static const ble_uuid128_t s_rx_uuid = BLE_UUID128_INIT(BLE_ACC_CHR_RX_UUID128);
static const ble_uuid128_t s_tx_uuid = BLE_UUID128_INIT(BLE_ACC_CHR_TX_UUID128);
static uint16_t s_tx_handle;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static ble_acc_ops_t s_ops;
static bool s_armed;
static uint16_t s_conn = BLE_HS_CONN_HANDLE_NONE, s_subscriber = BLE_HS_CONN_HANDLE_NONE;
static ble_addr_t s_peer;

esp_err_t ble_acc_configure(const ble_acc_ops_t *ops)
{
    if (ops && (!ops->on_frame || !ops->on_link)) return ESP_ERR_INVALID_ARG;
    portENTER_CRITICAL(&s_lock);
    if (s_armed) {
        portEXIT_CRITICAL(&s_lock);
        return ESP_ERR_INVALID_STATE;
    }
    s_ops = ops ? *ops : (ble_acc_ops_t){0};
    portEXIT_CRITICAL(&s_lock);
    return ESP_OK;
}

bool ble_acc_has_bond(void)
{
    /* 配对页面把存储故障显示为“已绑定”以禁止首次配对。输入窗口需要正向确认。 */
    bool bonded = false;
    return ble_pairing_store_has_peers(&bonded) == ESP_OK && bonded;
}

/* 发送 prompt 的 worker 只读取认证时保存的身份；实时连接描述由 NimBLE 加锁取得。 */
static bool live_owner(uint16_t conn, const ble_addr_t *peer)
{
    struct ble_gap_conn_desc desc;
    if (ble_gap_conn_find(conn, &desc)) return false;
    return ble_security_allowed(desc.sec_state.encrypted, desc.sec_state.authenticated,
        desc.sec_state.bonded, !ble_addr_cmp(peer, &desc.peer_id_addr), desc.sec_state.key_size);
}

bool ble_acc_arm(bool armed)
{
    portENTER_CRITICAL(&s_lock);
    s_armed = armed && s_ops.on_frame;
    uint16_t conn = s_armed ? s_conn : BLE_HS_CONN_HANDLE_NONE;
    ble_addr_t peer = s_peer;
    portEXIT_CRITICAL(&s_lock);
    return conn != BLE_HS_CONN_HANDLE_NONE && live_owner(conn, &peer);
}

void ble_acc_on_connection(uint16_t conn, bool up)
{
    portENTER_CRITICAL(&s_lock);
    bool changed = up ? s_conn != conn : s_conn == conn && conn != BLE_HS_CONN_HANDLE_NONE;
    if (changed) {
        s_conn = up ? conn : BLE_HS_CONN_HANDLE_NONE;
        if (up) s_peer = ble_ota_owner;
    }
    ble_acc_ops_t ops = s_ops;
    bool signal = changed && s_armed;
    portEXIT_CRITICAL(&s_lock);
    if (signal) ops.on_link(ops.ctx, up);
}

void ble_acc_gap_event(const struct ble_gap_event *event)
{
    if (event->type == BLE_GAP_EVENT_CONNECT && event->connect.status == 0) {
        /* 单连接控制器可能复用 handle；配对恢复的关机过程可屏蔽旧 DISCONNECT。 */
        portENTER_CRITICAL(&s_lock);
        s_conn = s_subscriber = BLE_HS_CONN_HANDLE_NONE;
        portEXIT_CRITICAL(&s_lock);
    } else if (event->type == BLE_GAP_EVENT_SUBSCRIBE && event->subscribe.attr_handle == s_tx_handle) {
        portENTER_CRITICAL(&s_lock);
        s_subscriber = event->subscribe.cur_notify ? event->subscribe.conn_handle : BLE_HS_CONN_HANDLE_NONE;
        portEXIT_CRITICAL(&s_lock);
    } else if (event->type == BLE_GAP_EVENT_DISCONNECT) {
        portENTER_CRITICAL(&s_lock);
        s_subscriber = BLE_HS_CONN_HANDLE_NONE;
        portEXIT_CRITICAL(&s_lock);
        ble_acc_on_connection(ble_ota_conn_handle, false);
    }
}

static int rx_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)attr;
    (void)arg;
    if (!ble_ota_callback_enter()) return BLE_ATT_ERR_UNLIKELY;
    portENTER_CRITICAL(&s_lock);
    ble_acc_ops_t ops = s_ops;
    bool armed = s_armed, connected = s_conn == conn;
    portEXIT_CRITICAL(&s_lock);
    uint8_t frame[ACC_FRAME_MAX];
    uint16_t len = 0;
    int rc = 0;
    if (!armed) rc = BLE_ATT_ERR_WRITE_NOT_PERMITTED;
    else if (!connected || !ble_ota_conn_authenticated(conn)) rc = BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
    else if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) rc = BLE_ATT_ERR_REQ_NOT_SUPPORTED;
    else if (ble_att_mtu(conn) < MTU_MIN || ble_hs_mbuf_to_flat(ctxt->om, frame, sizeof(frame), &len) || len < ACC_FRAME_MIN)
        rc = BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    else ops.on_frame(ops.ctx, frame, len);
    acc_wipe(frame, sizeof(frame));
    ble_ota_callback_leave();
    return rc;
}

static int tx_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn;
    (void)attr;
    (void)ctxt;
    (void)arg;
    return BLE_ATT_ERR_REQ_NOT_SUPPORTED;
}

const struct ble_gatt_chr_def ble_acc_characteristics[] = {
    {.uuid = &s_rx_uuid.u, .access_cb = rx_access, .flags = BLE_GATT_CHR_F_WRITE |
        BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN},
    {.uuid = &s_tx_uuid.u, .access_cb = tx_access, .flags = BLE_GATT_CHR_F_NOTIFY, .val_handle = &s_tx_handle},
    {0}
};

int ble_acc_send(const uint8_t *frame, size_t len)
{
    if (!frame || len < ACC_FRAME_MIN || len > ACC_FRAME_MAX) return -1;
    portENTER_CRITICAL(&s_lock);
    uint16_t conn = s_conn;
    ble_addr_t peer = s_peer;
    bool ready = s_armed && conn != BLE_HS_CONN_HANDLE_NONE && s_subscriber == conn;
    portEXIT_CRITICAL(&s_lock);
    if (!ready) return -2;
    if (!live_owner(conn, &peer) || ble_att_mtu(conn) < MTU_MIN) return -2;
    struct os_mbuf *om = ble_hs_mbuf_from_flat(frame, (uint16_t)len);
    if (!om) return -1;
    int rc = ble_gatts_notify_custom(conn, s_tx_handle, om);
    if (rc == BLE_HS_ENOTCONN) return -2;
    return rc ? -1 : 0;
}
