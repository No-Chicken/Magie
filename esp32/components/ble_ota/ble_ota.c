#include <stdatomic.h>
#include "ble_ota.h"
#include "ble_ota_internal.h"
#include "tinyrt_transport.h"
#include "ble_security_policy.h"
#include "ble_pairing_store.h"
#ifdef MAGIE_BLE_HIL
#include "ble_hil_identity.h"
#endif
#include "esp_random.h"
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#if CONFIG_BT_CONTROLLER_ENABLED
#include "esp_bt.h"
#endif
/* Load NimBLE feature configuration before the security-manager declarations. */
#include "host/ble_hs.h"
#include "host/ble_hs_stop.h"
#include "host/ble_store.h"
#include "host/ble_sm.h"
#if !defined(NIMBLE_BLE_SM) || !NIMBLE_BLE_SM
#error "TinyRT BLE requires the configured NimBLE security manager"
#endif
#ifdef ble_sm_inject_io
#error "ble_sm_inject_io must be the real NimBLE API, not its disabled-feature stub"
#endif
void ble_store_config_init(void);

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"

#include "host/ble_uuid.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static const char *TAG = "ble_ota";

/* 广播名。刻意短：广播包只有 31 字节，而这里还要放 flags 和 128 位 service UUID
   （光那个 UUID 就占 18 字节），名字长了会让 ble_gap_adv_set_fields() 直接失败。 */
#ifdef MAGIE_BLE_HIL
#define BLE_OTA_DEVICE_NAME  "MagieHIL"
#else
#define BLE_OTA_DEVICE_NAME  "Magie"
#endif

static const ble_uuid128_t s_svc_uuid  = BLE_UUID128_INIT(BLE_OTA_SVC_UUID128);
static const ble_uuid128_t s_ctrl_uuid = BLE_UUID128_INIT(BLE_OTA_CHR_CONTROL_UUID128);
static const ble_uuid128_t s_data_uuid = BLE_UUID128_INIT(BLE_OTA_CHR_DATA_UUID128);

/* sink 表：下标就是 START 里的 target。某格为 NULL = 那个 target 没人接收。
   ble_ota_sink 指向本次传输选中的那一格，只在 ble_ota_xfer_active 期间有效。 */
ble_ota_sink_t  ble_ota_sinks[BLE_OTA_TARGET_COUNT];
bool            ble_ota_sink_valid[BLE_OTA_TARGET_COUNT];
ble_ota_sink_t *ble_ota_sink;
bool     ble_ota_enabled;
/* Retain cleanup ownership across a failed stop/deinit so close can retry. */
bool     ble_ota_port_stopped;
/* 由 s_security_lock 保护；退出标志之后 host 不再访问 NimBLE 或本地会话。 */
bool     ble_ota_host_running;
bool     ble_ota_host_deinitialized;
#if CONFIG_BT_CONTROLLER_ENABLED
bool     ble_ota_controller_disabled;
#endif
bool     ble_ota_host_synced;      /*!< 协议栈已 sync，可以广播了 */
static uint8_t  s_addr_type;
uint16_t ble_ota_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_ctrl_val_handle;

/* 一次传输的状态。只被 NimBLE host 任务碰（所有 GATT 回调都在那里跑），
   所以不需要加锁；跨任务可见的进度是 sink 那一侧的事。 */
bool     ble_ota_xfer_active;
static uint32_t s_xfer_received;    /*!< 已校验通过并落 flash 的字节数 */

/* 当前块的暂存区。从 PSRAM 分配，只在传输期间存在。
   块在 CRC 通过之前不落 flash —— 理由见 ble_ota.h「流控」一节：esp_ota_write
   的游标只能前进，先写进去就没法重传了。 */
static uint8_t *s_chunk;
static uint32_t s_chunk_len;        /*!< 本块已攒的字节数 */
static bool     s_chunk_overflow;   /*!< 本块收超了；等 VERIFY 时一并报错 */
static int64_t  s_idle_deadline_us; /*!< 仅在固件或素材传输期间启用，由 host 线程检查 */
static uint32_t s_chunk_high_water; /*!< 当前块已收到的最大长度；重传相同前缀不续期 */

/* 分别累计传输总时长与 sink 耗时，在 finish 汇总吞吐和重传统计。 */
static uint64_t s_stat_sink_us;
static int64_t  s_stat_wall_start;
static uint32_t s_stat_retries;
/* Host-owned; retry only during an authenticated transfer, never while pairing.
 * The central can replace the interval chosen at CONNECT (Windows does so when
 * starting a transfer). Bound negotiation rather than fighting the central. */
static int64_t s_transfer_params_due_us;
static unsigned s_transfer_params_attempts;

static void ble_ota_advertise(void);
static atomic_bool s_advertising_paused;
static struct ble_npl_event s_advertising_event;
static const ble_uuid128_t s_mgmt_uuid = BLE_UUID128_INIT(
    0x6f,0x3a,0xd2,0x71,0x8c,0x5e,0x4b,0x19,0xa7,0x42,0x9d,0x0c,0x14,0xe4,0x77,0x53);
uint16_t ble_ota_mgmt_val_handle;
ble_ota_management_t ble_ota_management;
tinyrt_mgmt_rx_t ble_ota_mgmt_rx;
static int64_t s_mgmt_started_us;
static void management_tx_reset(void);
static portMUX_TYPE s_security_lock = portMUX_INITIALIZER_UNLOCKED;
static bool s_host_stop_requested, s_host_stop_done;
static bool s_security_loaded;
ble_ota_security_status_t ble_ota_security;
int64_t ble_ota_pairing_until_us;
ble_addr_t ble_ota_owner;
bool ble_ota_owner_valid;
/* host 回调与本地恢复的互斥入口。锁内只读写内存，不能调用 NimBLE。 */
unsigned ble_ota_callbacks;
bool ble_ota_recovering, ble_ota_recovery_cleared;

#ifdef MAGIE_BLE_HIL
static uint8_t s_hil_challenge[16];

static bool hil_pairing_active_locked(void)
{
    return !ble_ota_recovering && !s_host_stop_requested && !s_host_stop_done &&
           ble_ota_security.connected && !ble_ota_security.bonded &&
           ble_ota_pairing_until_us > esp_timer_get_time();
}

static void hil_hide_challenge(void)
{
    portENTER_CRITICAL(&s_security_lock);
    ble_ota_security.passkey_visible = false;
    portEXIT_CRITICAL(&s_security_lock);
}

bool ble_ota_hil_display_challenge(uint8_t out[16])
{
    if (!out) return false;
    portENTER_CRITICAL(&s_security_lock);
    bool visible = ble_ota_security.passkey_visible && hil_pairing_active_locked();
    if (visible) memcpy(out, s_hil_challenge, sizeof(s_hil_challenge));
    portEXIT_CRITICAL(&s_security_lock);
    return visible;
}
#endif

bool ble_ota_callback_enter(void)
{
    portENTER_CRITICAL(&s_security_lock);
    bool allowed = !ble_ota_recovering;
    if (allowed) ble_ota_callbacks++;
    portEXIT_CRITICAL(&s_security_lock);
    return allowed;
}
void ble_ota_callback_leave(void)
{
    portENTER_CRITICAL(&s_security_lock);
    ble_ota_callbacks--;
    portEXIT_CRITICAL(&s_security_lock);
}

static bool pairing_window(void)
{
    int64_t now=esp_timer_get_time();
    portENTER_CRITICAL(&s_security_lock);
    bool open=!ble_ota_security.bonded && ble_ota_pairing_until_us>now;
    portEXIT_CRITICAL(&s_security_lock);
    return open;
}
static void load_owner(void)
{
    ble_addr_t peers[1]; int count=0;
    int rc=ble_store_util_bonded_peers(peers,&count,1);
    ble_ota_owner_valid=(rc==0 && count==1);
    if(ble_ota_owner_valid)ble_ota_owner=peers[0];
    portENTER_CRITICAL(&s_security_lock);
    /* Store errors fail closed; they must not reopen first pairing. */
    ble_ota_security.bonded=ble_ota_owner_valid || rc!=0;
    s_security_loaded=true;
    portEXIT_CRITICAL(&s_security_lock);
    ESP_LOGI(TAG, "SEC owner_load rc=%d peers=%d owner_valid=%d", rc, count, ble_ota_owner_valid);
}
static bool authenticated(uint16_t conn)
{
    struct ble_gap_conn_desc desc;
    if(ble_gap_conn_find(conn,&desc)!=0)return false;
    bool owner=ble_ota_owner_valid && ble_addr_cmp(&ble_ota_owner,&desc.peer_id_addr)==0;
    return ble_security_allowed(desc.sec_state.encrypted,desc.sec_state.authenticated,
        desc.sec_state.bonded,owner,desc.sec_state.key_size);
}
bool ble_ota_conn_authenticated(uint16_t conn)
{
    return authenticated(conn);
}
static void update_security(uint16_t conn)
{
    load_owner();
    bool allowed=authenticated(conn);
    portENTER_CRITICAL(&s_security_lock);
    ble_ota_security.authenticated=allowed;
    if(allowed) { ble_ota_pairing_until_us=0;ble_ota_security.passkey_visible=false; }
    portEXIT_CRITICAL(&s_security_lock);
    struct ble_gap_conn_desc desc = {0};
    int desc_rc = ble_gap_conn_find(conn, &desc);
    bool owner = desc_rc == 0 && ble_ota_owner_valid && ble_addr_cmp(&ble_ota_owner, &desc.peer_id_addr) == 0;
    ESP_LOGI(TAG, "SEC update conn=%u desc_rc=%d encrypted=%u authenticated=%u bonded=%u "
             "owner=%d key_size=%u allowed=%d", (unsigned)conn, desc_rc,
             (unsigned)desc.sec_state.encrypted, (unsigned)desc.sec_state.authenticated,
             (unsigned)desc.sec_state.bonded, owner, (unsigned)desc.sec_state.key_size, allowed);
    ble_acc_on_connection(conn, allowed);
}
static int no_bond_eviction(struct ble_store_status_event *event,void *arg)
{ (void)event;(void)arg;return BLE_HS_ESTORE_CAP; }

esp_err_t ble_ota_management_configure(const ble_ota_management_t *management)
{
    if(ble_ota_enabled)return ESP_ERR_INVALID_STATE;
    if(management && !management->request)return ESP_ERR_INVALID_ARG;
    ble_ota_management=management?*management:(ble_ota_management_t){0};
    return ESP_OK;
}
esp_err_t ble_ota_pairing_open(uint32_t duration_ms)
{
    if(!ble_ota_enabled || duration_ms==0 || duration_ms>120000)return ESP_ERR_INVALID_STATE;
    int64_t until=esp_timer_get_time()+(int64_t)duration_ms*1000;
    portENTER_CRITICAL(&s_security_lock);
    if(ble_ota_security.bonded || ble_ota_recovering) { portEXIT_CRITICAL(&s_security_lock);return ESP_ERR_INVALID_STATE; }
#ifdef MAGIE_BLE_HIL
    ble_ota_security.passkey_visible=false;
#endif
    ble_ota_pairing_until_us=until;
    portEXIT_CRITICAL(&s_security_lock);
    return ESP_OK;
}
void ble_ota_security_status_get(ble_ota_security_status_t *out)
{
    if(!out)return;
    portENTER_CRITICAL(&s_security_lock);
    bool loaded=s_security_loaded;
    portEXIT_CRITICAL(&s_security_lock);
    if(!loaded) {
        bool bonded=false;
        esp_err_t err=ble_pairing_store_has_peers(&bonded);
        portENTER_CRITICAL(&s_security_lock);
        /* NVS 读取期间 host 可能已同步；运行时状态优先，不能被旧读取覆盖。 */
        if(!s_security_loaded) {
            ble_ota_security.bonded=bonded || err!=ESP_OK;
            s_security_loaded=true;
        }
        portEXIT_CRITICAL(&s_security_lock);
        if(err!=ESP_OK) ESP_LOGW(TAG,"stored pairing status unavailable: %s",esp_err_to_name(err));
    }
    int64_t now=esp_timer_get_time();
    portENTER_CRITICAL(&s_security_lock);
    *out=ble_ota_security;
    out->pairing_open=!ble_ota_recovering && !ble_ota_security.bonded && ble_ota_pairing_until_us>now;
    if(!out->pairing_open)out->passkey_visible=false;
    portEXIT_CRITICAL(&s_security_lock);
}
void ble_ota_management_disconnect(void)
{
    management_tx_reset();
    tinyrt_mgmt_reset(&ble_ota_mgmt_rx);
    if(ble_ota_management.disconnected)ble_ota_management.disconnected(ble_ota_management.ctx);
    portENTER_CRITICAL(&s_security_lock);
    ble_ota_security.connected=false;ble_ota_security.authenticated=false;ble_ota_security.passkey_visible=false;
    portEXIT_CRITICAL(&s_security_lock);
}

/* 只有 host 事件访问回复；timer 只向同一个 host 队列投递静态事件。 */
#define MGMT_TX_BATCH 2u
#define MGMT_TX_RETRY_US 10000
#define MGMT_TX_TIMEOUT_US 5000000
ble_ota_management_tx_state_t ble_ota_mgmt_tx;
static struct ble_npl_event s_mgmt_tx_event;
static struct ble_npl_eventq *s_mgmt_tx_queue;
static esp_timer_handle_t s_mgmt_tx_timer;
static bool s_mgmt_tx_event_ready;

static void management_tx_reset(void)
{
    ble_ota_mgmt_tx.active = false;
    ble_ota_mgmt_tx.conn = BLE_HS_CONN_HANDLE_NONE;
    ble_ota_mgmt_tx.length = ble_ota_mgmt_tx.offset = 0;
    if (s_mgmt_tx_timer) (void)esp_timer_stop(s_mgmt_tx_timer);
}

static void management_tx_timer(void *arg)
{
    (void)arg;
    /* NPL 的事件池和队列同容量，且本事件只有这个单次 timer 投递并去重。
     * 本回调不等待通知发送，也不访问连接或回复缓冲。 */
    ble_npl_eventq_put(s_mgmt_tx_queue, &s_mgmt_tx_event);
}

static esp_err_t management_tx_schedule(void)
{
    int64_t now = esp_timer_get_time();
    int64_t remaining = ble_ota_mgmt_tx.deadline_us - now;
    if (remaining <= 0) return ESP_ERR_TIMEOUT;
    int64_t delay = remaining < MGMT_TX_RETRY_US ? remaining : MGMT_TX_RETRY_US;
    ble_ota_mgmt_tx.next_us = now + delay;
    /* 断开前已入队的旧事件可能尚未消费，取消旧的一次计时再安排本轮。 */
    (void)esp_timer_stop(s_mgmt_tx_timer);
    return esp_timer_start_once(s_mgmt_tx_timer, (uint64_t)delay);
}

static void management_tx_event(struct ble_npl_event *event)
{
    (void)event;
    if (!ble_ota_callback_enter()) { management_tx_reset(); return; }
    if (!ble_ota_mgmt_tx.active) goto done;
    int64_t now = esp_timer_get_time();
    if (!ble_ota_enabled || ble_ota_mgmt_tx.conn != ble_ota_conn_handle ||
        !authenticated(ble_ota_mgmt_tx.conn) || now >= ble_ota_mgmt_tx.deadline_us) {
        management_tx_reset();
        goto done;
    }
    /* 旧 timer 的迟到事件不能提前发送新会话的数据。 */
    if (now < ble_ota_mgmt_tx.next_us) goto done;
    for (unsigned i = 0; i < MGMT_TX_BATCH; i++) {
        uint16_t size = ble_ota_mgmt_tx.length - ble_ota_mgmt_tx.offset;
        if (size > TINYRT_MGMT_FRAME_SIZE - TINYRT_MGMT_HEADER_SIZE)
            size = TINYRT_MGMT_FRAME_SIZE - TINYRT_MGMT_HEADER_SIZE;
        uint8_t frame[TINYRT_MGMT_FRAME_SIZE] = {0xa7, TINYRT_MGMT_VERSION,
            ble_ota_mgmt_tx.opcode, 1, (uint8_t)ble_ota_mgmt_tx.request_id,
            (uint8_t)(ble_ota_mgmt_tx.request_id >> 8), (uint8_t)ble_ota_mgmt_tx.length,
            (uint8_t)(ble_ota_mgmt_tx.length >> 8), (uint8_t)ble_ota_mgmt_tx.offset,
            (uint8_t)(ble_ota_mgmt_tx.offset >> 8)};
        memcpy(frame + TINYRT_MGMT_HEADER_SIZE,
               ble_ota_mgmt_tx.payload + ble_ota_mgmt_tx.offset, size);
        struct os_mbuf *om = ble_hs_mbuf_from_flat(frame, TINYRT_MGMT_HEADER_SIZE + size);
        /* notify_custom 无论成败都接管 om；重试重新构造同一片。 */
        int rc = om ? ble_gatts_notify_custom(ble_ota_mgmt_tx.conn, ble_ota_mgmt_val_handle, om)
                    : BLE_HS_ENOMEM;
        if (rc != 0) {
            if (rc != BLE_HS_ENOMEM && rc != BLE_HS_EAGAIN && rc != BLE_HS_EBUSY) {
                management_tx_reset();
                goto done;
            }
            break;
        }
        ble_ota_mgmt_tx.offset += size;
        if (ble_ota_mgmt_tx.offset == ble_ota_mgmt_tx.length) {
            management_tx_reset();
            goto done;
        }
    }
    if (management_tx_schedule() != ESP_OK) management_tx_reset();
done:
    ble_ota_callback_leave();
}

esp_err_t ble_ota_management_tx_init(void)
{
    s_mgmt_tx_queue = nimble_port_get_dflt_eventq();
    ble_npl_event_init(&s_mgmt_tx_event, management_tx_event, NULL);
    s_mgmt_tx_event_ready = true;
    const esp_timer_create_args_t args = {
        .callback = management_tx_timer, .name = "ble_mgmt_tx",
        .dispatch_method = ESP_TIMER_TASK,
    };
    esp_err_t err = esp_timer_create(&args, &s_mgmt_tx_timer);
    if (err != ESP_OK) {
        ble_npl_event_deinit(&s_mgmt_tx_event);
        s_mgmt_tx_event_ready = false;
        s_mgmt_tx_queue = NULL;
    }
    return err;
}

/* 调用者已等 host 退出，或 host 从未创建；先 join timer 再释放 NPL。 */
esp_err_t ble_ota_management_tx_deinit(void)
{
    if (s_mgmt_tx_timer) {
        esp_err_t err = esp_timer_stop_blocking(s_mgmt_tx_timer, portMAX_DELAY);
        if (err != ESP_OK) return err;
        err = esp_timer_delete(s_mgmt_tx_timer);
        if (err != ESP_OK) return err;
        s_mgmt_tx_timer = NULL;
    }
    if (s_mgmt_tx_event_ready) {
        ble_npl_eventq_remove(s_mgmt_tx_queue, &s_mgmt_tx_event);
        ble_npl_event_deinit(&s_mgmt_tx_event);
        s_mgmt_tx_event_ready = false;
        s_mgmt_tx_queue = NULL;
    }
    management_tx_reset();
    return ESP_OK;
}
static int management_access_inner(uint16_t conn,uint16_t attr,
    struct ble_gatt_access_ctxt *ctxt,void *arg)
{
    (void)attr;(void)arg;
    if(ctxt->op!=BLE_GATT_ACCESS_OP_WRITE_CHR)return BLE_ATT_ERR_UNLIKELY;
    if(!authenticated(conn))return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
    if(ble_ota_mgmt_tx.active)return BLE_ATT_ERR_INSUFFICIENT_RES;
    uint8_t frame[20];uint16_t length=0;
    if(ble_hs_mbuf_to_flat(ctxt->om,frame,sizeof(frame),&length)!=0)
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    int64_t now=esp_timer_get_time();
    if(ble_ota_mgmt_rx.active && now-s_mgmt_started_us>5000000)tinyrt_mgmt_reset(&ble_ota_mgmt_rx);
    if(!ble_ota_mgmt_rx.active)s_mgmt_started_us=now;
    int rc=tinyrt_mgmt_feed(&ble_ota_mgmt_rx,frame,length);
    if(rc<0)return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    if(rc>0)return 0;
    if(ble_ota_mgmt_rx.response) { tinyrt_mgmt_reset(&ble_ota_mgmt_rx);return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN; }
    uint8_t *reply=ble_ota_mgmt_tx.payload;uint16_t reply_length=254,status=0xff01;
    if(!ble_management_allowed(ble_ota_xfer_active,ble_ota_mgmt_rx.opcode)) { status=6;reply_length=0; }
    else if(ble_ota_management.request)status=ble_ota_management.request(ble_ota_management.ctx,ble_ota_mgmt_rx.opcode,
        ble_ota_mgmt_rx.payload,ble_ota_mgmt_rx.total,reply+2,&reply_length);
    else reply_length=0;
    if(reply_length>254) { status=0xff02;reply_length=0; }
    if(status)reply_length=0;
    reply[0]=(uint8_t)status;reply[1]=(uint8_t)(status>>8);
    ble_ota_mgmt_tx.conn=conn;ble_ota_mgmt_tx.opcode=ble_ota_mgmt_rx.opcode;
    ble_ota_mgmt_tx.request_id=ble_ota_mgmt_rx.request_id;
    ble_ota_mgmt_tx.length=(uint16_t)(reply_length+2);ble_ota_mgmt_tx.offset=0;
    ble_ota_mgmt_tx.deadline_us=esp_timer_get_time()+MGMT_TX_TIMEOUT_US;
    ble_ota_mgmt_tx.active=true;
    esp_err_t err=management_tx_schedule();
    if(err!=ESP_OK)management_tx_reset();
    tinyrt_mgmt_reset(&ble_ota_mgmt_rx);
    return err!=ESP_OK?BLE_ATT_ERR_INSUFFICIENT_RES:0;
}


/* ---------------- sink 的包装：保证 begin 之后必然有 finish 或 abort ---------------- */

static void xfer_abort(void)
{
    s_idle_deadline_us = 0;
    s_transfer_params_due_us = 0;
    if (!ble_ota_xfer_active) {
        return;
    }
    ble_ota_xfer_active = false;
    s_xfer_received = 0;
    s_chunk_len = 0;
    s_chunk_overflow = false;
    /* 缓冲在这里还回去而不是留着复用：射频关掉之后这 32 KB 没有理由继续占着，
       而下一次传输一定会经过 START，那时再分配。 */
    free(s_chunk);
    s_chunk = NULL;
    if (ble_ota_sink) {
        ble_ota_sink->abort(ble_ota_sink->ctx);
        /* 清掉是为了让「传输结束后又收到 data 写」这种情况打在一个显式的
           NULL 检查上，而不是打在上一次那个已经 abort 过的 sink 上。 */
        ble_ota_sink = NULL;
    }
}

static void xfer_expire(int64_t now)
{
    if (s_idle_deadline_us && now > s_idle_deadline_us) {
        ESP_LOGW(TAG, "transfer stalled after %" PRIu32 " verified bytes", s_xfer_received);
        xfer_abort();
    }
}

/* ---------------- control：命令解析 ---------------- */

static void ack_send(uint8_t opcode, esp_err_t err)
{
    /* 没订阅 notify 时 ble_gatts_notify_custom() 自己会静默返回，所以这里不用判断
       对端有没有订阅。 */
    ble_ota_ack_t ack = {
        .opcode   = opcode,
        .ok       = (err == ESP_OK) ? 1 : 0,
        .err      = (uint16_t)(err & 0xFFFF),
        .received = s_xfer_received,
    };
    struct os_mbuf *om = ble_hs_mbuf_from_flat(&ack, sizeof(ack));
    if (om == NULL) {
        ESP_LOGW(TAG, "ack alloc failed (op=0x%02x)", opcode);
        return;
    }
    ble_gatts_notify_custom(ble_ota_conn_handle, s_ctrl_val_handle, om);
}

static void ble_ota_tune_phy(uint16_t conn_handle);

static esp_err_t ctrl_start(const uint8_t *buf, uint16_t len)
{
    /* target 是后加的，省略等于 0（固件）—— 只刷固件的旧对端因此不用改。 */
    if (len != 1 + sizeof(uint32_t) && len != 1 + sizeof(uint32_t) + 1) {
        return ESP_ERR_INVALID_SIZE;
    }
    /* 重复 START：先把上一次收干净。对端重连后重试是正常流程，不该因为上一次没
       收完就拒绝。 */
    xfer_abort();

    uint32_t total;
    memcpy(&total, buf + 1, sizeof(total));   /* memcpy 而不是强转：buf 没有对齐保证 */

    uint8_t target = (len > 1 + sizeof(uint32_t)) ? buf[1 + sizeof(uint32_t)]
                                                  : BLE_OTA_TARGET_APP;
    if (target >= BLE_OTA_TARGET_COUNT || !ble_ota_sink_valid[target]) {
        /* 越界和「这一格没人注册」合成同一个答复：对端能做的事一样（换 target
           或者别传），而区分开来只会多一个它无法利用的错误码。 */
        ESP_LOGW(TAG, "target %u not available", target);
        return ESP_ERR_NOT_SUPPORTED;
    }
    ble_ota_sink = &ble_ota_sinks[target];

    /* 块缓冲使用 PSRAM，减少内部 SRAM 占用；仅在任务上下文访问。
       sink 负责满足其存储接口对输入缓冲的要求。 */
    s_chunk = heap_caps_malloc(BLE_OTA_CHUNK_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_chunk == NULL) {
        ESP_LOGE(TAG, "chunk buffer alloc failed (%d bytes)", BLE_OTA_CHUNK_SIZE);
        ble_ota_sink = NULL;
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err = ble_ota_sink->begin(ble_ota_sink->ctx, total);
    if (err != ESP_OK) {
        free(s_chunk);
        s_chunk = NULL;
        /* begin 失败时不能留着 ble_ota_sink：它的 begin 没成功，所以后面任何路径都
           不该再对它调 abort（sink 的契约是 begin 之后才必然有 finish/abort）。 */
        ble_ota_sink = NULL;
        return err;
    }
    ble_ota_xfer_active = true;
    s_xfer_received = 0;
    s_chunk_len = 0;
    s_chunk_overflow = false;
    s_stat_sink_us = 0;
    s_stat_retries = 0;
    s_stat_wall_start = esp_timer_get_time();
    s_chunk_high_water = 0;
    if (target == BLE_OTA_TARGET_APP || target == BLE_OTA_TARGET_ASSET)
        s_idle_deadline_us = s_stat_wall_start + OTA_TRANSFER_IDLE_US;
    s_transfer_params_attempts = 0;
    /* Let the PHY procedure and START response complete before negotiation. */
    s_transfer_params_due_us = s_stat_wall_start + 1000000;
    /* 已认证并完成 sink 初始化，避开连接初期 DLE/加密与 PHY 的事务冲突。 */
    ble_ota_tune_phy(ble_ota_conn_handle);
    ESP_LOGI(TAG, "transfer start, %" PRIu32 " bytes announced, target %u",
             total, target);
    return ESP_OK;
}

/*
 * VERIFY：对一次账，通过就把这块落 flash。
 *
 * 三件事按顺序挡：长度、CRC、然后才是 flash。前两项失败都**不动 flash 也不动
 * s_xfer_received**，只把块缓冲清空 —— 于是对端收到 ok=0 之后从 received 处重发
 * 一块就行，本机这边像什么都没发生过。这个「失败即无副作用」是分块重传的全部意义。
 *
 * flash 写失败是另一回事：那不是空口问题，重传也没用（flash 坏了/分区满了），
 * 所以直接作废整次传输。
 */
static esp_err_t ctrl_verify(const uint8_t *buf, uint16_t len)
{
    if (!ble_ota_xfer_active) {
        return ESP_ERR_INVALID_STATE;
    }
    if (len != 1 + 2 * sizeof(uint32_t)) {
        return ESP_ERR_INVALID_SIZE;
    }

    uint32_t want_len, want_crc;
    memcpy(&want_len, buf + 1, sizeof(want_len));
    memcpy(&want_crc, buf + 1 + sizeof(want_len), sizeof(want_crc));

    if (s_chunk_overflow || want_len > BLE_OTA_CHUNK_SIZE) {
        ESP_LOGW(TAG, "chunk overflow (declared %" PRIu32 ", cap %d)",
                 want_len, BLE_OTA_CHUNK_SIZE);
        s_chunk_len = 0;
        s_chunk_overflow = false;
        return ESP_ERR_INVALID_SIZE;
    }
    if (s_chunk_len != want_len) {
        /* 最常见的失败，也正是 write command 换来的那个风险：中间丢了包。 */
        ESP_LOGW(TAG, "chunk length mismatch: got %" PRIu32 ", want %" PRIu32
                 " (%" PRId32 " bytes lost)",
                 s_chunk_len, want_len, (int32_t)(want_len - s_chunk_len));
        s_chunk_len = 0;
        s_stat_retries++;
        return ESP_ERR_INVALID_SIZE;
    }

    /* 长度对上了还要算 CRC：链路层的 24 位 CRC 保证「到达的包内容正确」，但保证
       不了顺序和不重复，而那两种错误在长度上是看不出来的。 */
    uint32_t crc = esp_rom_crc32_le(0, s_chunk, s_chunk_len);
    if (crc != want_crc) {
        ESP_LOGW(TAG, "chunk CRC mismatch: got 0x%08" PRIx32 ", want 0x%08" PRIx32,
                 crc, want_crc);
        s_chunk_len = 0;
        s_stat_retries++;
        return ESP_ERR_INVALID_CRC;
    }

    int64_t t0 = esp_timer_get_time();
    esp_err_t err = ble_ota_sink->write(ble_ota_sink->ctx, s_chunk, s_chunk_len);
    if (err != ESP_OK) {
        /* flash 写不进去：重传解决不了，整次作废。 */
        ESP_LOGE(TAG, "sink write failed: %s", esp_err_to_name(err));
        xfer_abort();
        return err;
    }
    int64_t written_at = esp_timer_get_time();
    s_stat_sink_us += (uint64_t)(written_at - t0);
    if (s_idle_deadline_us && s_chunk_len) {
        s_idle_deadline_us = written_at + OTA_TRANSFER_IDLE_US;
        s_chunk_high_water = 0;
    }
    s_xfer_received += s_chunk_len;
    s_chunk_len = 0;
    return ESP_OK;
}

static esp_err_t ctrl_finish(void)
{
    if (!ble_ota_xfer_active) {
        return ESP_ERR_INVALID_STATE;
    }
    /* 缓冲里还有没落地的字节 = 对端漏了最后一块的 VERIFY。这时候 finish 会把尾巴
       静默丢掉，而镜像少几 KB 恰好通不过签名校验，报出来的错会指向签名而不是这里 ——
       所以在这挡住，让错误落在真正的原因上。 */
    if (s_chunk_len != 0) {
        ESP_LOGE(TAG, "finish with %" PRIu32 " unverified bytes pending",
                 s_chunk_len);
        return ESP_ERR_INVALID_STATE;
    }
    /* 无论成败都要退出 active：失败的话上层已经把这次传输作废了，再往里写字节
       只会写到一个已经关掉的 handle 上。 */
    ble_ota_xfer_active = false;
    s_idle_deadline_us = 0;
    s_transfer_params_due_us = 0;
    esp_err_t err = ble_ota_sink->finish(ble_ota_sink->ctx);

    int64_t wall_ms = (esp_timer_get_time() - s_stat_wall_start) / 1000;
    ESP_LOGI(TAG, "transfer finish: %s, %" PRIu32 " bytes in %" PRId64 " ms "
             "(%" PRId64 " KB/s, sink %" PRIu64 " ms, %" PRIu32 " retries)",
             esp_err_to_name(err), s_xfer_received, wall_ms,
             wall_ms > 0 ? (int64_t)s_xfer_received * 1000 / wall_ms / 1024 : 0,
             s_stat_sink_us / 1000, s_stat_retries);

    free(s_chunk);
    s_chunk = NULL;
    /* finish 已经跑过，sink 的契约就算完成了；留着指针会让后续误调 abort 变成
       「一次 begin 收到两次结束」。 */
    ble_ota_sink = NULL;
    return err;
}

/*
 * ERASE：清空某个 target 的存储。
 *
 * 刻意不复用 START/FINISH 那套状态：清空不产生字节，没有块、没有 CRC、没有进度，
 * 硬塞进传输状态机只会让「传输中」多一种不传输的含义。
 *
 * 传输进行中拒绝，而不是先 abort 再擦：那会让一条命令有两个副作用，而对端发
 * ERASE 的时候多半并不知道还有一次传输没收完（比如上一次断连留下的）。让它先
 * 显式 ABORT，意图才是清楚的。
 */
static esp_err_t ctrl_erase(const uint8_t *buf, uint16_t len)
{
    if (len != 1 + 1) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (ble_ota_xfer_active) {
        ESP_LOGW(TAG, "erase refused: transfer in progress");
        return ESP_ERR_INVALID_STATE;
    }

    uint8_t target = buf[1];
    if (target >= BLE_OTA_TARGET_COUNT || !ble_ota_sink_valid[target] ||
        ble_ota_sinks[target].erase_all == NULL) {
        /* 三种情况合成一个答复，理由和 ctrl_start 里一样：对端能做的事相同。 */
        ESP_LOGW(TAG, "erase target %u not available", target);
        return ESP_ERR_NOT_SUPPORTED;
    }

    ESP_LOGI(TAG, "erase target %u", target);
    return ble_ota_sinks[target].erase_all(ble_ota_sinks[target].ctx);
}

static int ctrl_access_inner(uint16_t conn_handle, uint16_t attr_handle,
                       struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)attr_handle; (void)arg;
    if(!authenticated(conn_handle))return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;

    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    /* 最长的一条命令是 VERIFY：opcode + 块长 + CRC = 9 字节。START 带上 target
       是 6 字节，也装得下。 */
    uint8_t  buf[1 + 2 * sizeof(uint32_t)];
    uint16_t len = 0;
    int rc = ble_hs_mbuf_to_flat(ctxt->om, buf, sizeof(buf), &len);
    if (rc != 0 || len < 1) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }

    uint8_t opcode = buf[0];
    esp_err_t err;
    xfer_expire(esp_timer_get_time());
    switch (opcode) {
    case BLE_OTA_OP_START:
        err = ctrl_start(buf, len);
        break;
    case BLE_OTA_OP_FINISH:
        err = ctrl_finish();
        break;
    case BLE_OTA_OP_ABORT:
        xfer_abort();
        err = ESP_OK;
        break;
    case BLE_OTA_OP_VERIFY:
        err = ctrl_verify(buf, len);
        break;
    case BLE_OTA_OP_ERASE:
        err = ctrl_erase(buf, len);
        break;
    default:
        ESP_LOGW(TAG, "unknown opcode 0x%02x", opcode);
        return BLE_ATT_ERR_REQ_NOT_SUPPORTED;
    }

    /* 命令本身格式合法就回 ATT 成功，业务结果放在 notify 里。两者分开是因为
       ATT 的错误码空间表达不了 esp_err_t，而对端需要知道到底哪一步失败了。 */
    ack_send(opcode, err);
    return 0;
}

/* ---------------- data：固件字节 ---------------- */

/*
 * 收到的字节只往块缓冲里攒，不落 flash，也不回任何错误给对端 —— 用 write command
 * 时对端根本不看返回值（fire-and-forget），所以这里返回什么都无所谓，错误必须留到
 * VERIFY 那一步集中报。
 *
 * 因此这个函数刻意做得很轻：memcpy 加一次计数。它是整个传输里被调用最频繁的路径
 * （每 ~500 字节一次），而对端连续灌的时候 NimBLE 的接收队列就靠这里跑得够快才不
 * 溢出 —— 在这里做 CRC 或写 flash 会直接变成丢包。
 */
static int data_access_inner(uint16_t conn_handle, uint16_t attr_handle,
                       struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)attr_handle; (void)arg;
    if(!authenticated(conn_handle))return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;

    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    int64_t now = esp_timer_get_time();
    xfer_expire(now);
    if (!ble_ota_xfer_active) {
        /* 没 START 就写数据：拒掉而不是默默忽略，否则对端会以为传输在进行。
           （write command 下这个错误码到不了对端，但 write request 下能到。） */
        return BLE_ATT_ERR_UNLIKELY;
    }

    /* 直接遍历 mbuf 链，不先拷成一块连续内存：MTU 517 下一个包就有 512 字节，
       多一次中转纯属浪费；反正目的地是我们自己的缓冲，逐段 memcpy 进去就是。 */
    for (struct os_mbuf *om = ctxt->om; om != NULL; om = SLIST_NEXT(om, om_next)) {
        if (om->om_len == 0) {
            continue;
        }
        if (s_chunk_len + om->om_len > BLE_OTA_CHUNK_SIZE) {
            /* 对端灌超了一块的容量：只可能是两边的 CHUNK_SIZE 不一致，或者对端漏
               发了 VERIFY。不在这里 abort —— 记个标志，等 VERIFY 来了一并回错误，
               对端才知道发生了什么（这条路径上没法通知它）。 */
            s_chunk_overflow = true;
            return 0;
        }
        memcpy(s_chunk + s_chunk_len, om->om_data, om->om_len);
        s_chunk_len += om->om_len;
    }
    if (s_idle_deadline_us && !s_chunk_overflow && s_chunk_len > s_chunk_high_water) {
        s_chunk_high_water = s_chunk_len;
        s_idle_deadline_us = now + OTA_TRANSFER_IDLE_US;
    }
    return 0;
}

/* ---------------- GATT 表 ---------------- */

/*
 * data 同时给 WRITE 和 WRITE_NO_RSP：对端应当用后者（write command）连续灌，前者
 * 留着是因为它不要成本，而且用通用工具（nRF Connect）手工试协议时只有带响应的写
 * 能看到结果。流控靠分块 VERIFY，不靠 ATT 层的响应（理由见 ble_ota.h「流控」一节）。
 *
 * 所有写入要求 LE SC + MITM + 持久绑定，业务签名另行验证。
 * 仅首次物理配对窗口接受新的手机；已绑定后不自动替换密钥。
 */
static int management_access(uint16_t conn, uint16_t attr,
    struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    if (!ble_ota_callback_enter()) return BLE_ATT_ERR_UNLIKELY;
    int rc=management_access_inner(conn,attr,ctxt,arg);
    ble_ota_callback_leave();
    return rc;
}
static int ctrl_access(uint16_t conn, uint16_t attr,
    struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    if (!ble_ota_callback_enter()) return BLE_ATT_ERR_UNLIKELY;
    int rc=ctrl_access_inner(conn,attr,ctxt,arg);
    ble_ota_callback_leave();
    return rc;
}
static int data_access(uint16_t conn, uint16_t attr,
    struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    if (!ble_ota_callback_enter()) return BLE_ATT_ERR_UNLIKELY;
    int rc=data_access_inner(conn,attr,ctxt,arg);
    ble_ota_callback_leave();
    return rc;
}
const struct ble_gatt_svc_def ble_ota_gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_svc_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid       = &s_ctrl_uuid.u,
                .access_cb  = ctrl_access,
                .flags      = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN,
                .val_handle = &s_ctrl_val_handle,
            }, {
                .uuid       = &s_data_uuid.u,
                .access_cb  = data_access,
                .flags      = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN,
            }, {
                .uuid=&s_mgmt_uuid.u,
                .access_cb=management_access,
                .flags=BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_NOTIFY |
                    BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN,
                .val_handle=&ble_ota_mgmt_val_handle,
            }, {
                0,      /* 本 service 没有更多 characteristic */
            }
        },
    },
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &ble_acc_service_uuid.u,
        .characteristics = ble_acc_characteristics,
    }, {
        0,              /* 没有更多 service */
    },
};

/* ---------------- GAP ---------------- */

/* 连接后请求间隔；PHY 在已认证的 START 成功后请求，对端可以不给。
   为什么必须主动要：默认值是由 central 定的，而 Windows/手机给的默认是为「省电的
   小数据量外设」优化的（间隔几十毫秒、每个连接事件只发一包），批量传固件正好是
   最不适合那套默认值的场景。

   三样各解决一件事，缺一件都会卡在别处：
     2M PHY     —— 空口速率 1→2 Mbps。控制器支持（SOC_BLE_50_SUPPORTED）。
     连接间隔   —— 从 ~30 ms 压到 7.5-15 ms。每个连接事件至少能来一个包，
                   所以间隔直接是「每秒最少多少包」的分母。
     DLE        —— 链路层单帧从 27 字节放到 251，由 main 锁定的 IDF v6.0.2 的
                   ble_gap_event_connect_call() 在应用连接回调返回后自动请求。
                   应用不重复发起：保留唯一的 IDF 请求，避免重复协商。
                   旧 IDF v5.5.4 实机曾在重复请求后超时；v6.0.2 源码仍在同一
                   回调路径自动请求 DLE，本次不增加版本兼容分支。 */
static void ble_ota_tune_phy(uint16_t conn_handle)
{
    /* 2M PHY：收发都要。BLE_GAP_LE_PHY_2M_MASK 单独给，不带 1M 的回退位 ——
       带上的话控制器可能就直接留在 1M 上了。 */
    int rc = ble_gap_set_prefered_le_phy(conn_handle,
                                     BLE_GAP_LE_PHY_2M_MASK,
                                     BLE_GAP_LE_PHY_2M_MASK,
                                     BLE_GAP_LE_PHY_CODED_ANY);
    if (rc != 0) {
        ESP_LOGW(TAG, "2M PHY request failed (rc=%d), staying on 1M", rc);
    }
}

static int ble_ota_tune_conn(uint16_t conn_handle)
{

    /* 间隔单位是 1.25 ms：6 = 7.5 ms（BLE 允许的最小值），12 = 15 ms。
       给一个区间而不是死值，让对端在它自己的调度约束下挑。
       latency=0：不允许跳过连接事件 —— 省电在这里是反作用。
       supervision timeout 单位 10 ms，500 = 5 s，比默认的 720 短一些，
       断线能更快被察觉；太短则一次射频抖动就会掉线。 */
    struct ble_gap_upd_params params = {
        .itvl_min            = 6,
        .itvl_max            = 12,
        .latency             = 0,
        .supervision_timeout = 500,
        .min_ce_len          = 0,
        .max_ce_len          = 0,
    };
    int rc = ble_gap_update_params(conn_handle, &params);
    if (rc != 0) {
        ESP_LOGW(TAG, "conn param update failed (rc=%d), keeping peer's default", rc);
    }

    /* DLE 由 IDF 在本回调返回后发起；见上面的版本与所有权说明。 */
    return rc;
}

void ble_ota_transfer_poll(void)
{
    int64_t now = esp_timer_get_time();
    xfer_expire(now);
    if (!ble_ota_xfer_active || !s_transfer_params_due_us ||
        now < s_transfer_params_due_us || s_transfer_params_attempts >= 3 ||
        ble_ota_conn_handle == BLE_HS_CONN_HANDLE_NONE) return;
    /* Poll at most once a second even when the host queue is busy with data. */
    s_transfer_params_due_us = now + 1000000;
    struct ble_gap_conn_desc desc;
    if (ble_gap_conn_find(ble_ota_conn_handle, &desc) != 0 ||
        !authenticated(ble_ota_conn_handle)) return;
    if (desc.conn_itvl <= 12 && desc.conn_latency == 0) return;
    s_transfer_params_attempts++;
    s_transfer_params_due_us = now + 5000000;
    int rc = ble_ota_tune_conn(ble_ota_conn_handle);
    ESP_LOGI(TAG, "transfer conn request %u/3: old_itvl=%u latency=%u rc=%d",
             s_transfer_params_attempts, (unsigned)desc.conn_itvl,
             (unsigned)desc.conn_latency, rc);
    /* Errors, including an in-flight update, consume the bounded budget.
     * They never fail or replay the transfer, and cannot weaken authentication. */
}

static int gap_event_inner(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    ble_acc_gap_event(event);

    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            ble_ota_conn_handle = event->connect.conn_handle;
            portENTER_CRITICAL(&s_security_lock);
            ble_ota_security.connected=true;ble_ota_security.authenticated=false;
            portEXIT_CRITICAL(&s_security_lock);
            load_owner();
            struct ble_gap_conn_desc connected;
            bool known=ble_gap_conn_find(ble_ota_conn_handle,&connected)==0 && ble_ota_owner_valid &&
                ble_addr_cmp(&ble_ota_owner,&connected.peer_id_addr)==0;
            bool window_open = pairing_window();
            ESP_LOGI(TAG, "SEC connect conn=%u known=%d owner_valid=%d window=%d",
                     (unsigned)ble_ota_conn_handle, known, ble_ota_owner_valid, window_open);
            if(!known && !window_open) {
                ESP_LOGW(TAG, "SEC connect rejected: unknown peer and pairing window closed");
                ble_gap_terminate(ble_ota_conn_handle,BLE_ERR_REM_USER_CONN_TERM);
                return 0;
            }
            /* OS displays the passkey input prompt. No application-layer secret. */
            int security_rc=ble_gap_security_initiate(ble_ota_conn_handle);
            ESP_LOGI(TAG, "SEC security_initiate conn=%u rc=%d", (unsigned)ble_ota_conn_handle, security_rc);
            if(security_rc!=0 && security_rc!=BLE_HS_EALREADY) {
                ESP_LOGW(TAG, "SEC connect rejected: security initiation failed rc=%d", security_rc);
                ble_gap_terminate(ble_ota_conn_handle,BLE_ERR_REM_USER_CONN_TERM);
                return 0;
            }
            ESP_LOGI(TAG, "connected (handle=%d)", ble_ota_conn_handle);
            /* 只允许一个连接（CONFIG_BT_NIMBLE_MAX_CONNECTIONS=1），所以这里
               不再重新广播——否则第二个 central 连上来会被控制器拒掉，对端看到的
               是一个莫名的连接失败。不广播 = 设备在扫描列表里消失 = 语义正确。 */
            ble_ota_tune_conn(ble_ota_conn_handle);
        } else {
            ESP_LOGW(TAG, "connect failed (status=%d), re-advertising",
                     event->connect.status);
            ble_ota_advertise();
        }
        return 0;

    case BLE_GAP_EVENT_PASSKEY_ACTION: {
#ifdef MAGIE_BLE_HIL
        hil_hide_challenge();
#endif
        bool window_open = pairing_window();
        ESP_LOGI(TAG, "SEC passkey conn=%u action=%u window=%d",
                 (unsigned)event->passkey.conn_handle, (unsigned)event->passkey.params.action, window_open);
        if(!window_open || event->passkey.params.action!=BLE_SM_IOACT_DISP) {
            ESP_LOGW(TAG, "SEC passkey rejected: closed window or unsupported action");
            ble_gap_terminate(event->passkey.conn_handle,BLE_ERR_REM_USER_CONN_TERM);
            return 0;
        }
        struct ble_sm_io io={.action=BLE_SM_IOACT_DISP};
#ifdef MAGIE_BLE_HIL
        uint8_t challenge[16];
        portENTER_CRITICAL(&s_security_lock);
        int64_t window_end=ble_ota_pairing_until_us;
        bool active=hil_pairing_active_locked() && event->passkey.conn_handle==ble_ota_conn_handle;
        portEXIT_CRITICAL(&s_security_lock);
        uint32_t pin;
        if (!active || ble_hil_new_challenge(&pin,challenge)!=ESP_OK) {
            ble_gap_terminate(event->passkey.conn_handle,BLE_ERR_REM_USER_CONN_TERM);
            return 0;
        }
        io.passkey=pin;
#else
        io.passkey=esp_random()%1000000;
        portENTER_CRITICAL(&s_security_lock);
        ble_ota_security.passkey=io.passkey;ble_ota_security.passkey_visible=true;
        portEXIT_CRITICAL(&s_security_lock);
#endif
        int inject_rc = ble_sm_inject_io(event->passkey.conn_handle, &io);
#ifdef MAGIE_BLE_HIL
        portENTER_CRITICAL(&s_security_lock);
        bool publish=inject_rc==0 && hil_pairing_active_locked() && window_end==ble_ota_pairing_until_us;
        if (publish) {
            memcpy(s_hil_challenge,challenge,sizeof(s_hil_challenge));
            ble_ota_security.passkey=pin;
            ble_ota_security.passkey_visible=true;
        }
        portEXIT_CRITICAL(&s_security_lock);
        if (!publish && inject_rc==0) {
            ble_gap_terminate(event->passkey.conn_handle,BLE_ERR_REM_USER_CONN_TERM);
            return 0;
        }
#endif
        ESP_LOGI(TAG, "SEC inject_io conn=%u action=%u rc=%d",
                 (unsigned)event->passkey.conn_handle, (unsigned)io.action, inject_rc);
        if(inject_rc!=0)
            ble_gap_terminate(event->passkey.conn_handle,BLE_ERR_REM_USER_CONN_TERM);
        return 0;
    }
    case BLE_GAP_EVENT_REPEAT_PAIRING:
        ESP_LOGW(TAG, "SEC repeat_pairing ignored");
        return BLE_GAP_REPEAT_PAIRING_IGNORE;
    case BLE_GAP_EVENT_ENC_CHANGE:
        ESP_LOGI(TAG, "SEC enc_change conn=%u status=%d",
                 (unsigned)event->enc_change.conn_handle, event->enc_change.status);
        if(event->enc_change.status!=0) {
#ifdef MAGIE_BLE_HIL
            hil_hide_challenge();
#endif
            ble_gap_terminate(event->enc_change.conn_handle,BLE_ERR_REM_USER_CONN_TERM);
        } else update_security(event->enc_change.conn_handle);
        return 0;
    case BLE_GAP_EVENT_PARING_COMPLETE:
#ifdef MAGIE_BLE_HIL
        hil_hide_challenge();
#endif
        ESP_LOGI(TAG, "SEC pairing_complete conn=%u status=%d",
                 (unsigned)event->pairing_complete.conn_handle, event->pairing_complete.status);
        if(event->pairing_complete.status!=0)
            ble_gap_terminate(event->pairing_complete.conn_handle,BLE_ERR_REM_USER_CONN_TERM);
        else update_security(event->pairing_complete.conn_handle);
        return 0;
    case BLE_GAP_EVENT_CONN_UPDATE:
        /* 协商的结果落在这里。itvl 单位 1.25 ms —— 这一行和下面的 PHY 那行是
           「为什么传得这么快/这么慢」的直接答案，所以即使成功也打出来。 */
        {
            struct ble_gap_conn_desc desc;
            if (ble_gap_conn_find(event->conn_update.conn_handle, &desc) == 0) {
                ESP_LOGI(TAG, "conn updated (status=%d): itvl %d (%d.%02d ms), "
                         "latency %d, timeout %d",
                         event->conn_update.status, desc.conn_itvl,
                         desc.conn_itvl * 125 / 100, (desc.conn_itvl * 125) % 100,
                         desc.conn_latency, desc.supervision_timeout);
            }
        }
        return 0;

    case BLE_GAP_EVENT_PHY_UPDATE_COMPLETE:
        /* 1 = 1M, 2 = 2M, 3 = coded。想看到的是 2。 */
        ESP_LOGI(TAG, "PHY updated (status=%d): tx %d, rx %d",
                 event->phy_updated.status, event->phy_updated.tx_phy,
                 event->phy_updated.rx_phy);
        return 0;

    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "disconnected (reason=%d)", event->disconnect.reason);
        ble_ota_conn_handle = BLE_HS_CONN_HANDLE_NONE;
        /* 传到一半断线：作废。半个固件留在 flash 里没有意义，而 esp_ota 的 handle
           必须显式关掉，否则会一直占着。 */
        xfer_abort();
        ble_ota_management_disconnect();
        if (ble_ota_enabled) {
            ble_ota_advertise();
        }
        return 0;

    case BLE_GAP_EVENT_MTU:
        /* 只打日志。这条是 OTA 吞吐的第一现场：PC 端协商到多少直接决定每包能写多少，
           传得慢的时候先看这里是不是退回到了 23（默认最小 MTU）。 */
        ESP_LOGI(TAG, "MTU now %d", event->mtu.value);
        return 0;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        /* 用的是 BLE_HS_FOREVER，正常不会走到这里；真到了就重新开，否则设备会
           无声无息地从扫描列表里消失。 */
        if (ble_ota_enabled) {
            ble_ota_advertise();
        }
        return 0;

    default:
        return 0;
    }
}

static int gap_event(struct ble_gap_event *event, void *arg)
{
    if (!ble_ota_callback_enter()) {
        /* stop 尚未完成时可能收到队列内的旧 CONNECT；不能恢复 owner 状态。 */
        if (event->type==BLE_GAP_EVENT_CONNECT && event->connect.status==0)
            ble_gap_terminate(event->connect.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
        return 0;
    }
    int rc=gap_event_inner(event,arg);
    ble_ota_callback_leave();
    return rc;
}
static void ble_ota_advertise(void)
{
    if(atomic_load(&s_advertising_paused)) return;
    struct ble_hs_adv_fields fields;
    memset(&fields, 0, sizeof(fields));

    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.name = (uint8_t *)BLE_OTA_DEVICE_NAME;
    fields.name_len = (uint8_t)strlen(BLE_OTA_DEVICE_NAME);
    fields.name_is_complete = 1;
    /* 把 128 位 service UUID 放进广播包：PC 端据此过滤，不必靠名字认设备
       （名字会重，UUID 不会）。加上 flags 和名字刚好塞得进 31 字节。 */
    fields.uuids128 = (ble_uuid128_t *)&s_svc_uuid;
    fields.num_uuids128 = 1;
    fields.uuids128_is_complete = 1;

    int rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "adv_set_fields failed (rc=%d)", rc);
        return;
    }

    struct ble_gap_adv_params adv_params;
    memset(&adv_params, 0, sizeof(adv_params));
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;

    rc = ble_gap_adv_start(s_addr_type, NULL, BLE_HS_FOREVER,
                           &adv_params, gap_event, NULL);
    if (rc != 0 && rc != BLE_HS_EALREADY) {
        ESP_LOGE(TAG, "adv_start failed (rc=%d)", rc);
        return;
    }
    ESP_LOGI(TAG, "advertising as \"%s\"", BLE_OTA_DEVICE_NAME);
}

static void advertising_event(struct ble_npl_event *event)
{
    (void)event;
    if(!ble_ota_callback_enter()) return;
    if(atomic_load(&s_advertising_paused)) (void)ble_gap_adv_stop();
    else if(ble_ota_host_synced && ble_ota_conn_handle==BLE_HS_CONN_HANDLE_NONE) ble_ota_advertise();
    ble_ota_callback_leave();
}
void ble_ota_pause_advertising(bool paused)
{
    if(!ble_ota_callback_enter()) return;
    atomic_store(&s_advertising_paused,paused);
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(),&s_advertising_event);
    ble_ota_callback_leave();
}

/* ---------------- 协议栈生命周期 ---------------- */

static void on_sync_inner(void)
{
    /* 确保有一个可用的身份地址，然后问 NimBLE 该用哪种地址类型广播。
       这两步不能省：地址没定下来时 ble_gap_adv_start() 会失败。 */
#ifdef MAGIE_BLE_HIL
    uint8_t address_be[6], address_le[6];
    if (ble_hil_identity_address(address_be) != ESP_OK) return;
    for (unsigned i = 0; i < sizeof(address_le); ++i)
        address_le[i] = address_be[sizeof(address_le) - 1 - i];
    int rc = ble_hs_id_set_rnd(address_le);
    if (rc != 0) {
        ESP_LOGE(TAG, "test identity setup failed (rc=%d)", rc);
        return;
    }
    s_addr_type = BLE_OWN_ADDR_RANDOM;
#else
    int rc = ble_hs_util_ensure_addr(0);
    if (rc != 0) {
        ESP_LOGE(TAG, "ensure_addr failed (rc=%d)", rc);
        return;
    }
    rc = ble_hs_id_infer_auto(0, &s_addr_type);
    if (rc != 0) {
        ESP_LOGE(TAG, "infer_auto failed (rc=%d)", rc);
        return;
    }
#endif

    uint8_t addr[6] = {0};
    ble_hs_id_copy_addr(s_addr_type, addr, NULL);
    /* 倒序打印：BLE 的地址在空口上是小端，而所有工具（nRF Connect、bleak）
       显示的都是大端，这里跟工具一致，方便直接对照。 */
    ESP_LOGI(TAG, "BLE address %02x:%02x:%02x:%02x:%02x:%02x",
             addr[5], addr[4], addr[3], addr[2], addr[1], addr[0]);

    load_owner();
    ble_ota_host_synced = true;
    ble_ota_advertise();
}

static void on_reset_inner(int reason)
{
    /* 控制器复位：所有连接和 handle 都失效了。协议栈会自己再跑一次 on_sync，
       那时会重新广播，这里只需要把传输作废、状态清干净。 */
    ESP_LOGE(TAG, "host reset (reason=%d)", reason);
    ble_ota_conn_handle = BLE_HS_CONN_HANDLE_NONE;
    ble_ota_host_synced = false;
    xfer_abort();
    ble_ota_management_disconnect();
}

static void on_sync(void)
{
    if (!ble_ota_callback_enter()) return;
    on_sync_inner();
    ble_ota_callback_leave();
}
static void on_reset(int reason)
{
    if (!ble_ota_callback_enter()) return;
    on_reset_inner(reason);
    ble_ota_callback_leave();
}
static struct ble_npl_event s_host_stop_event;
static struct ble_hs_stop_listener s_host_stop_listener;
static bool s_host_stop_event_ready;
/* 请求、结果和任务句柄由 s_security_lock 保护；生命周期 API 由调用者串行执行。 */
static int s_host_stop_result;
TaskHandle_t ble_ota_host_task_handle;
/* 验签需要完整 12 KB 栈，开机即预留内部 DRAM，避免控制器启动后抢连续堆块。
 * 静态缓冲仅在停止方确认旧任务已挂起并删除后才能复用。 */
_Alignas(16) static DRAM_ATTR StackType_t s_host_stack[NIMBLE_HS_STACK_SIZE / sizeof(StackType_t)];
static DRAM_ATTR StaticTask_t s_host_tcb;

/* 区分内部内存预算不足和连续块不足；同时观察重试前后的资源回收。 */
static void log_start_heap(const char *stage)
{
    const uint32_t internal = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    const uint32_t external = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    ESP_LOGI(TAG, "start heap %s: internal free=%zu largest=%zu | external free=%zu largest=%zu",
             stage, heap_caps_get_free_size(internal),
             heap_caps_get_largest_free_block(internal),
             heap_caps_get_free_size(external),
             heap_caps_get_largest_free_block(external));
}

static void host_stop_complete(int status, void *arg)
{
    (void)arg;
    /* SDK 在 host 的断连/超时事件内完成停止；当前事件完全返回后才能退出循环。 */
    portENTER_CRITICAL(&s_security_lock);
    s_host_stop_result = status;
    s_host_stop_done = true;
    portEXIT_CRITICAL(&s_security_lock);
}

static void host_stop_event(struct ble_npl_event *event)
{
    (void)event;
    /* ble_hs_stop 会移除队列里的 callout，只能由该队列的唯一消费者调用。
     * nimble_port_stop 还会等待 host 事件，不能在这里阻塞等待自身。 */
    ble_ota_enabled = false;
    management_tx_reset();
    int rc = ble_hs_stop(&s_host_stop_listener, host_stop_complete, NULL);
    if (rc == BLE_HS_EALREADY) {
        host_stop_complete(0, NULL);
    } else if (rc != 0 && rc != BLE_HS_EBUSY) {
        portENTER_CRITICAL(&s_security_lock);
        if (!s_host_stop_done) {
            s_host_stop_requested = false;
            s_host_stop_result = rc;
            ble_ota_enabled = true;
        }
        portEXIT_CRITICAL(&s_security_lock);
    }
}

static void host_task(void *param)
{
    (void)param;
    portENTER_CRITICAL(&s_security_lock);
    ble_ota_host_task_handle = xTaskGetCurrentTaskHandle();
    portEXIT_CRITICAL(&s_security_lock);
    /* 与公开 port_run 相同的默认队列分发；停止由上面的异步 listener 完成。 */
    struct ble_npl_eventq *queue = nimble_port_get_dflt_eventq();
    for (;;) {
        struct ble_npl_event *event = ble_npl_eventq_get(queue, ble_npl_time_ms_to_ticks32(1000));
        if (event) ble_npl_event_run(event);
        portENTER_CRITICAL(&s_security_lock);
        bool done = s_host_stop_done;
        bool stopping = s_host_stop_requested;
        portEXIT_CRITICAL(&s_security_lock);
        if (done) break;
        if (!stopping && ble_ota_callback_enter()) {
            ble_ota_transfer_poll();
            ble_ota_callback_leave();
        }
    }
    portENTER_CRITICAL(&s_security_lock);
    ble_ota_host_running = false;
    portEXIT_CRITICAL(&s_security_lock);
    /* 停止方确认实际挂起后删除，避免自删除仍在 IDLE 回收链表时复用 TCB。 */
    vTaskSuspend(NULL);
}

static esp_err_t deinit_stopped_port(void)
{
    /* 与 nimble_port_deinit 顺序相同，但保留各成功阶段。
     * controller 关闭失败后不能再次释放已经销毁的 host。 */
    esp_err_t err = ble_ota_management_tx_deinit();
    if (err != ESP_OK) return err;
    if (s_host_stop_event_ready) {
        /* host 已退出或从未创建；停止事件已经消费，且没有其他投递者。 */
        ble_npl_eventq_remove(nimble_port_get_dflt_eventq(),&s_advertising_event);
        ble_npl_event_deinit(&s_advertising_event);
        ble_npl_event_deinit(&s_host_stop_event);
        s_host_stop_event_ready = false;
    }
    if (!ble_ota_host_deinitialized) {
        err = esp_nimble_deinit();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "host deinit failed: %s", esp_err_to_name(err));
            return err;
        }
        ble_ota_host_deinitialized = true;
    }
#if CONFIG_BT_CONTROLLER_ENABLED
    if (!ble_ota_controller_disabled) {
        err = esp_bt_controller_disable();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "controller disable failed: %s", esp_err_to_name(err));
            return err;
        }
        ble_ota_controller_disabled = true;
    }
    err = esp_bt_controller_deinit();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "controller deinit failed: %s", esp_err_to_name(err));
        return err;
    }
    ble_ota_controller_disabled = false;
#endif
    ble_ota_host_deinitialized = false;
    ble_ota_port_stopped = false;
    portENTER_CRITICAL(&s_security_lock);
    s_host_stop_requested = s_host_stop_done = false;
    s_host_stop_result = 0;
    portEXIT_CRITICAL(&s_security_lock);
    ble_pairing_store_reset();
    return ESP_OK;
}

esp_err_t ble_ota_start(const ble_ota_sink_t *const *sinks)
{
    if (sinks == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    /* 校验在拷之前一次做完：一格缺回调就整个拒绝，而不是拷一半然后在
       某个 target 上运行时才炸。 */
    /* 配对页允许全部为空：只开放认证，不接受任何数据目标。 */
    for (int i = 0; i < BLE_OTA_TARGET_COUNT; i++) {
        const ble_ota_sink_t *s = sinks[i];
        if (s == NULL) {
            continue;   /* 这个 target 没人接收，合法 */
        }
        if (s->begin == NULL || s->write == NULL || s->finish == NULL ||
            s->abort == NULL) {
            ESP_LOGE(TAG, "sink %d has missing callbacks", i);
            return ESP_ERR_INVALID_ARG;
        }
    }
    portENTER_CRITICAL(&s_security_lock);
    bool stopping = s_host_stop_requested;
    portEXIT_CRITICAL(&s_security_lock);
    if (stopping && !ble_ota_port_stopped) return ESP_ERR_INVALID_STATE;
    /* 上次初始化成功而任务创建/清理失败时，先完成旧 port 的释放。 */
    if (ble_ota_port_stopped) {
        esp_err_t cleanup_err = deinit_stopped_port();
        if (cleanup_err != ESP_OK) return cleanup_err;
        ble_ota_enabled = false;
    }
    if (ble_ota_enabled) {
        return ESP_OK;
    }

    /* 实机反复启停：内部可用约 38 KiB 时控制器分配失败会进入 ROM assert，
     * 而非返回可恢复错误。启动前保留已验证的预算门槛；调用者可释放 UI
     * 对象后重试。连续块下限依据成功启动日志，不假定 ROM 内部分配布局。 */
    const uint32_t start_caps=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT;
    size_t start_free=heap_caps_get_free_size(start_caps);
    size_t start_largest=heap_caps_get_largest_free_block(start_caps);
    if(start_free<44u*1024u) {
        ESP_LOGW(TAG,"controller start deferred: internal free=%zu largest=%zu need_free=%u",
                 start_free,start_largest,44u*1024u);
        return ESP_ERR_NO_MEM;
    }

    for (int i = 0; i < BLE_OTA_TARGET_COUNT; i++) {
        ble_ota_sink_valid[i] = (sinks[i] != NULL);
        if (ble_ota_sink_valid[i]) {
            ble_ota_sinks[i] = *sinks[i];
        }
    }

    log_start_heap("before port init");
    esp_err_t err = nimble_port_init();
    log_start_heap("after port init");
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init failed: %s", esp_err_to_name(err));
        return err;
    }
    /* init 失败的回滚由 SDK 完成；只有完整成功后才接管清理所有权。 */
    ble_ota_port_stopped = true;
    err = ble_ota_management_tx_init();
    if (err != ESP_OK) goto fail;
    ble_npl_event_init(&s_host_stop_event, host_stop_event, NULL);
    atomic_store(&s_advertising_paused,false);
    ble_npl_event_init(&s_advertising_event,advertising_event,NULL);
    s_host_stop_event_ready = true;

    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.sync_cb  = on_sync;
    ble_hs_cfg.store_status_cb=no_bond_eviction;
    ble_hs_cfg.sm_io_cap=BLE_HS_IO_DISPLAY_ONLY;
    ble_hs_cfg.sm_bonding=1;ble_hs_cfg.sm_mitm=1;
    ble_hs_cfg.sm_sc=1;ble_hs_cfg.sm_sc_only=1;ble_hs_cfg.sm_sec_lvl=4;
    ble_hs_cfg.sm_our_key_dist=BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist=BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_store_config_init();


    int rc = ble_gatts_count_cfg(ble_ota_gatt_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "gatts_count_cfg failed (rc=%d)", rc);
        err = ESP_FAIL;
        goto fail;
    }
    rc = ble_gatts_add_svcs(ble_ota_gatt_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "gatts_add_svcs failed (rc=%d)", rc);
        err = ESP_FAIL;
        goto fail;
    }

    rc = ble_svc_gap_device_name_set(BLE_OTA_DEVICE_NAME);
    if (rc != 0) {
        ESP_LOGW(TAG, "device_name_set failed (rc=%d)", rc);
    }

    ble_ota_enabled = true;
    ble_ota_port_stopped = false;
    portENTER_CRITICAL(&s_security_lock);
    ble_ota_host_running = true;
    portEXIT_CRITICAL(&s_security_lock);
    /* 广播仍等控制器 sync 完（on_sync），沿用 SDK 的栈、优先级和核配置。 */
    TaskHandle_t host = xTaskCreateStaticPinnedToCore(host_task, "nimble_host",
            NIMBLE_HS_STACK_SIZE, NULL, configMAX_PRIORITIES - 4,
            s_host_stack, &s_host_tcb, NIMBLE_CORE);
    if (!host) {
        portENTER_CRITICAL(&s_security_lock);
        ble_ota_host_running = false;
        portEXIT_CRITICAL(&s_security_lock);
        ble_ota_enabled = false;
        ble_ota_port_stopped = true;
        ESP_LOGE(TAG, "host task allocation failed (%u bytes)",
                 (unsigned)NIMBLE_HS_STACK_SIZE);
        log_start_heap("host task allocation failed");
        heap_caps_print_heap_info(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        err = ESP_ERR_NO_MEM;
        goto fail;
    }
    portENTER_CRITICAL(&s_security_lock);
    ble_ota_host_task_handle = host;
    portEXIT_CRITICAL(&s_security_lock);
    return ESP_OK;

fail:
    /* 没有 host 任务，不能调用需要事件循环响应的 nimble_port_stop。
     * 清理失败保留 ble_ota_port_stopped，下一次 start/stop 可再次清理。 */
    (void)deinit_stopped_port();
    log_start_heap("after failed start cleanup");
    ble_ota_enabled = false;
    ble_ota_host_synced = false;
    return err;
}

static esp_err_t stop_host(void)
{
    if (ble_ota_port_stopped) return ESP_OK;
    portENTER_CRITICAL(&s_security_lock);
    if (ble_ota_host_task_handle == xTaskGetCurrentTaskHandle()) {
        portEXIT_CRITICAL(&s_security_lock);
        return ESP_ERR_INVALID_STATE;
    }
    bool post = !s_host_stop_requested;
    if (post) {
        s_host_stop_requested = true;
        s_host_stop_result = 0;
    }
    portEXIT_CRITICAL(&s_security_lock);
    if (post) ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_host_stop_event);
    int64_t deadline = esp_timer_get_time() + 5000000;
    for (;;) {
        portENTER_CRITICAL(&s_security_lock);
        bool running = ble_ota_host_running;
        bool pending = s_host_stop_requested;
        int result = s_host_stop_result;
        TaskHandle_t host = ble_ota_host_task_handle;
        portEXIT_CRITICAL(&s_security_lock);
        /* eSuspended 同时确认任务已从两个核的运行槽退出；此后可同步删除。 */
        if (!running && host && eTaskGetState(host) == eSuspended) {
            vTaskDelete(host);
            portENTER_CRITICAL(&s_security_lock);
            ble_ota_host_task_handle = NULL;
            portEXIT_CRITICAL(&s_security_lock);
            break;
        }
        if (!pending && result) {
            ESP_LOGE(TAG, "host stop failed (rc=%d)", result);
            return ESP_FAIL;
        }
        /* 超时不释放还在运行的 host/事件/会话；后续 stop 继续等待同一个请求。 */
        if (esp_timer_get_time() >= deadline) return ESP_ERR_TIMEOUT;
        vTaskDelay(1);
    }
    ble_ota_port_stopped = true;
    xfer_abort();
    ble_ota_management_disconnect();
    /* host 已停止，本次页面开启的配对窗口及配对码不能带到下次启动。 */
    portENTER_CRITICAL(&s_security_lock);
    ble_ota_pairing_until_us = 0;
    ble_ota_security.passkey = 0;
    portEXIT_CRITICAL(&s_security_lock);
    ble_ota_conn_handle = BLE_HS_CONN_HANDLE_NONE;
    ble_ota_host_synced = false;
    return ESP_OK;
}

esp_err_t ble_ota_stop(void)
{
    bool was_enabled = ble_ota_enabled;
    portENTER_CRITICAL(&s_security_lock);
    bool stopping = s_host_stop_requested;
    portEXIT_CRITICAL(&s_security_lock);
    if (ble_ota_enabled || ble_ota_port_stopped || stopping) {
        esp_err_t err = stop_host();
        if (err != ESP_OK) return err;
        err = deinit_stopped_port();
        if (err != ESP_OK) {
            /* 未创建 host 的失败启动不能在清理重试时变成已启用。 */
            ble_ota_enabled = was_enabled;
            return err;
        }
    }
    ble_ota_enabled = false;
    ble_ota_host_synced = false;
    ble_ota_port_stopped = false;
    ble_ota_conn_handle = BLE_HS_CONN_HANDLE_NONE;
    ble_pairing_store_reset();
    portENTER_CRITICAL(&s_security_lock);
    ble_ota_recovering = ble_ota_recovery_cleared = false;
    portEXIT_CRITICAL(&s_security_lock);
    ESP_LOGI(TAG, "stopped, radio released");
    return ESP_OK;
}

esp_err_t ble_ota_pairing_recover(uint32_t duration_ms)
{
    if (duration_ms > 120000) return ESP_ERR_INVALID_ARG;
    portENTER_CRITICAL(&s_security_lock);
    /* 回调入口和 START 共用这一道门：不能只凭 UI 上一帧快照判断空闲。
     * stop/clear/restart 失败后保持门关闭，并允许本地用户重试。 */
    bool allowed = ble_ota_recovering || (!ble_ota_callbacks && ble_ota_enabled && ble_ota_host_synced &&
        ble_ota_security.bonded && !ble_ota_xfer_active);
    if (allowed) ble_ota_recovering = true;
    portEXIT_CRITICAL(&s_security_lock);
    if (!allowed) return ESP_ERR_INVALID_STATE;

    if (!ble_ota_recovery_cleared) {
        esp_err_t err = stop_host();
        if (err != ESP_OK) return err;
        int rc = ble_pairing_store_clear_peers();
        if (rc) {
            ble_ota_enabled = true; /* 保留本地会话所有权；此时 host 已静止。 */
            ESP_LOGE(TAG, "peer store clear failed (rc=%d)", rc);
            return ESP_FAIL;
        }
        ble_ota_owner_valid = false;
        memset(&ble_ota_owner, 0, sizeof(ble_ota_owner));
        portENTER_CRITICAL(&s_security_lock);
        memset(&ble_ota_security, 0, sizeof(ble_ota_security));
        ble_ota_pairing_until_us = 0;
        portEXIT_CRITICAL(&s_security_lock);
        ble_ota_recovery_cleared = true;
    }
    ble_ota_sink_t saved[BLE_OTA_TARGET_COUNT];
    const ble_ota_sink_t *sinks[BLE_OTA_TARGET_COUNT] = {0};
    for (int i=0; i<BLE_OTA_TARGET_COUNT; i++) {
        if (ble_ota_sink_valid[i]) { saved[i]=ble_ota_sinks[i]; sinks[i]=&saved[i]; }
    }
    esp_err_t err = ble_ota_stop();
    if (err != ESP_OK) return err;
    err = ble_ota_start(sinks);
    if (err == ESP_OK && duration_ms) err = ble_ota_pairing_open(duration_ms);
    if (err != ESP_OK) {
        portENTER_CRITICAL(&s_security_lock);
        ble_ota_recovering = ble_ota_recovery_cleared = true;
        portEXIT_CRITICAL(&s_security_lock);
    }
    return err;
}

bool ble_ota_is_enabled(void)
{
    return ble_ota_enabled;
}

bool ble_ota_is_connected(void)
{
    return ble_ota_conn_handle != BLE_HS_CONN_HANDLE_NONE;
}
