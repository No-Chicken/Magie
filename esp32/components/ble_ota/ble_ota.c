#include "ble_ota.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"

#include "host/ble_hs.h"
#include "host/ble_uuid.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static const char *TAG = "ble_ota";

/* 广播名。刻意短：广播包只有 31 字节，而这里还要放 flags 和 128 位 service UUID
   （光那个 UUID 就占 18 字节），名字长了会让 ble_gap_adv_set_fields() 直接失败。 */
#define BLE_OTA_DEVICE_NAME  "EEBadge"

static const ble_uuid128_t s_svc_uuid  = BLE_UUID128_INIT(BLE_OTA_SVC_UUID128);
static const ble_uuid128_t s_ctrl_uuid = BLE_UUID128_INIT(BLE_OTA_CHR_CONTROL_UUID128);
static const ble_uuid128_t s_data_uuid = BLE_UUID128_INIT(BLE_OTA_CHR_DATA_UUID128);

/* sink 表：下标就是 START 里的 target。某格为 NULL = 那个 target 没人接收。
   s_sink 指向本次传输选中的那一格，只在 s_xfer_active 期间有效。 */
static ble_ota_sink_t  s_sinks[BLE_OTA_TARGET_COUNT];
static bool            s_sink_valid[BLE_OTA_TARGET_COUNT];
static ble_ota_sink_t *s_sink;
static bool     s_enabled;
static bool     s_host_synced;      /*!< 协议栈已 sync，可以广播了 */
static uint8_t  s_addr_type;
static uint16_t s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_ctrl_val_handle;

/* 一次传输的状态。只被 NimBLE host 任务碰（所有 GATT 回调都在那里跑），
   所以不需要加锁；跨任务可见的进度是 sink 那一侧的事。 */
static bool     s_xfer_active;
static uint32_t s_xfer_received;    /*!< 已校验通过并落 flash 的字节数 */

/* 当前块的暂存区。从 PSRAM 分配，只在传输期间存在。
   块在 CRC 通过之前不落 flash —— 理由见 ble_ota.h「流控」一节：esp_ota_write
   的游标只能前进，先写进去就没法重传了。 */
static uint8_t *s_chunk;
static uint32_t s_chunk_len;        /*!< 本块已攒的字节数 */
static bool     s_chunk_overflow;   /*!< 本块收超了；等 VERIFY 时一并报错 */

/* 传输质量的账，传完在 finish 时汇总一行。
   sink 和墙上时间分开记：sink 占大头说明 flash 是瓶颈，空口占大头说明是连接参数
   或 PHY 的问题，两者的修法完全不同 —— 没有这两个数就只能猜。
   （实测基线：2.6 MB / 56 s，其中 sink 约 19%，空口 7.7 ms/包。） */
static uint64_t s_stat_sink_us;
static int64_t  s_stat_wall_start;
static uint32_t s_stat_retries;

static void ble_ota_advertise(void);

/* ---------------- sink 的包装：保证 begin 之后必然有 finish 或 abort ---------------- */

static void xfer_abort(void)
{
    if (!s_xfer_active) {
        return;
    }
    s_xfer_active = false;
    s_xfer_received = 0;
    s_chunk_len = 0;
    s_chunk_overflow = false;
    /* 缓冲在这里还回去而不是留着复用：射频关掉之后这 32 KB 没有理由继续占着，
       而下一次传输一定会经过 START，那时再分配。 */
    free(s_chunk);
    s_chunk = NULL;
    if (s_sink) {
        s_sink->abort(s_sink->ctx);
        /* 清掉是为了让「传输结束后又收到 data 写」这种情况打在一个显式的
           NULL 检查上，而不是打在上一次那个已经 abort 过的 sink 上。 */
        s_sink = NULL;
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
    ble_gatts_notify_custom(s_conn_handle, s_ctrl_val_handle, om);
}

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
    if (target >= BLE_OTA_TARGET_COUNT || !s_sink_valid[target]) {
        /* 越界和「这一格没人注册」合成同一个答复：对端能做的事一样（换 target
           或者别传），而区分开来只会多一个它无法利用的错误码。 */
        ESP_LOGW(TAG, "target %u not available", target);
        return ESP_ERR_NOT_SUPPORTED;
    }
    s_sink = &s_sinks[target];

    /* 块缓冲走 PSRAM：32 KB 在内部 SRAM 里是一大块（总共才 222 KB，还要给 LVGL 的
       刷屏缓冲），而 PSRAM 有 8 MB 且这块缓冲不在中断上下文里被碰。
       spi_flash 发现源在 PSRAM 时会自己倒一次内部缓冲，所以 esp_ota_write 照样能用。*/
    s_chunk = heap_caps_malloc(BLE_OTA_CHUNK_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_chunk == NULL) {
        ESP_LOGE(TAG, "chunk buffer alloc failed (%d bytes)", BLE_OTA_CHUNK_SIZE);
        s_sink = NULL;
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err = s_sink->begin(s_sink->ctx, total);
    if (err != ESP_OK) {
        free(s_chunk);
        s_chunk = NULL;
        /* begin 失败时不能留着 s_sink：它的 begin 没成功，所以后面任何路径都
           不该再对它调 abort（sink 的契约是 begin 之后才必然有 finish/abort）。 */
        s_sink = NULL;
        return err;
    }
    s_xfer_active = true;
    s_xfer_received = 0;
    s_chunk_len = 0;
    s_chunk_overflow = false;
    s_stat_sink_us = 0;
    s_stat_retries = 0;
    s_stat_wall_start = esp_timer_get_time();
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
    if (!s_xfer_active) {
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
    esp_err_t err = s_sink->write(s_sink->ctx, s_chunk, s_chunk_len);
    if (err != ESP_OK) {
        /* flash 写不进去：重传解决不了，整次作废。 */
        ESP_LOGE(TAG, "sink write failed: %s", esp_err_to_name(err));
        xfer_abort();
        return err;
    }
    s_stat_sink_us += (uint64_t)(esp_timer_get_time() - t0);
    s_xfer_received += s_chunk_len;
    s_chunk_len = 0;
    return ESP_OK;
}

static esp_err_t ctrl_finish(void)
{
    if (!s_xfer_active) {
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
    s_xfer_active = false;
    esp_err_t err = s_sink->finish(s_sink->ctx);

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
    s_sink = NULL;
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
    if (s_xfer_active) {
        ESP_LOGW(TAG, "erase refused: transfer in progress");
        return ESP_ERR_INVALID_STATE;
    }

    uint8_t target = buf[1];
    if (target >= BLE_OTA_TARGET_COUNT || !s_sink_valid[target] ||
        s_sinks[target].erase_all == NULL) {
        /* 三种情况合成一个答复，理由和 ctrl_start 里一样：对端能做的事相同。 */
        ESP_LOGW(TAG, "erase target %u not available", target);
        return ESP_ERR_NOT_SUPPORTED;
    }

    ESP_LOGI(TAG, "erase target %u", target);
    return s_sinks[target].erase_all(s_sinks[target].ctx);
}

static int ctrl_access(uint16_t conn_handle, uint16_t attr_handle,
                       struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)arg;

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
static int data_access(uint16_t conn_handle, uint16_t attr_handle,
                       struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)arg;

    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    if (!s_xfer_active) {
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
    return 0;
}

/* ---------------- GATT 表 ---------------- */

/*
 * data 同时给 WRITE 和 WRITE_NO_RSP：对端应当用后者（write command）连续灌，前者
 * 留着是因为它不要成本，而且用通用工具（nRF Connect）手工试协议时只有带响应的写
 * 能看到结果。流控靠分块 VERIFY，不靠 ATT 层的响应（理由见 ble_ota.h「流控」一节）。
 *
 * 都没有 *_ENC 标志：没有配对，所以没有加密链路可要求。安全边界是固件签名，
 * 不是空口权限，理由见 sdkconfig.defaults 里 SECURE_SIGNED_APPS 那段。
 */
static const struct ble_gatt_svc_def s_gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_svc_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid       = &s_ctrl_uuid.u,
                .access_cb  = ctrl_access,
                .flags      = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &s_ctrl_val_handle,
            }, {
                .uuid       = &s_data_uuid.u,
                .access_cb  = data_access,
                .flags      = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
            }, {
                0,      /* 本 service 没有更多 characteristic */
            }
        },
    },
    {
        0,              /* 没有更多 service */
    },
};

/* ---------------- GAP ---------------- */

/* 连上之后主动争取吞吐。这三样都是「请求」，对端可以不给，所以失败只打日志不当错误。
   为什么必须主动要：默认值是由 central 定的，而 Windows/手机给的默认是为「省电的
   小数据量外设」优化的（间隔几十毫秒、每个连接事件只发一包），批量传固件正好是
   最不适合那套默认值的场景。

   三样各解决一件事，缺一件都会卡在别处：
     2M PHY     —— 空口速率 1→2 Mbps。控制器支持（SOC_BLE_50_SUPPORTED）。
     连接间隔   —— 从 ~30 ms 压到 7.5-15 ms。每个连接事件至少能来一个包，
                   所以间隔直接是「每秒最少多少包」的分母。
     DLE        —— 链路层单帧从 27 字节放到 251。不开的话一个 512 字节的 ATT 包
                   要拆成 20 个链路层帧，而拆出来的帧要排在后续连接事件里发。
                   这一项是 MTU 517 能不能真正兑现成吞吐的前提。 */
static void ble_ota_tune_conn(uint16_t conn_handle)
{
    int rc;

    /* 2M PHY：收发都要。BLE_GAP_LE_PHY_2M_MASK 单独给，不带 1M 的回退位 ——
       带上的话控制器可能就直接留在 1M 上了。 */
    rc = ble_gap_set_prefered_le_phy(conn_handle,
                                     BLE_GAP_LE_PHY_2M_MASK,
                                     BLE_GAP_LE_PHY_2M_MASK,
                                     BLE_GAP_LE_PHY_CODED_ANY);
    if (rc != 0) {
        ESP_LOGW(TAG, "2M PHY request failed (rc=%d), staying on 1M", rc);
    }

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
    rc = ble_gap_update_params(conn_handle, &params);
    if (rc != 0) {
        ESP_LOGW(TAG, "conn param update failed (rc=%d), keeping peer's default", rc);
    }

    /* DLE。251/2120 是链路层允许的最大值（字节数/微秒数）。 */
    rc = ble_hs_hci_util_set_data_len(conn_handle, 251, 2120);
    if (rc != 0) {
        ESP_LOGW(TAG, "data length extension failed (rc=%d)", rc);
    }
}

static int gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;

    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            s_conn_handle = event->connect.conn_handle;
            ESP_LOGI(TAG, "connected (handle=%d)", s_conn_handle);
            /* 只允许一个连接（CONFIG_BT_NIMBLE_MAX_CONNECTIONS=1），所以这里
               不再重新广播——否则第二个 central 连上来会被控制器拒掉，对端看到的
               是一个莫名的连接失败。不广播 = 设备在扫描列表里消失 = 语义正确。 */
            ble_ota_tune_conn(s_conn_handle);
        } else {
            ESP_LOGW(TAG, "connect failed (status=%d), re-advertising",
                     event->connect.status);
            ble_ota_advertise();
        }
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
        s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
        /* 传到一半断线：作废。半个固件留在 flash 里没有意义，而 esp_ota 的 handle
           必须显式关掉，否则会一直占着。 */
        xfer_abort();
        if (s_enabled) {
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
        if (s_enabled) {
            ble_ota_advertise();
        }
        return 0;

    default:
        return 0;
    }
}

static void ble_ota_advertise(void)
{
    struct ble_hs_adv_fields fields;
    memset(&fields, 0, sizeof(fields));

    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.name = (uint8_t *)BLE_OTA_DEVICE_NAME;
    fields.name_len = strlen(BLE_OTA_DEVICE_NAME);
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

/* ---------------- 协议栈生命周期 ---------------- */

static void on_sync(void)
{
    /* 确保有一个可用的身份地址，然后问 NimBLE 该用哪种地址类型广播。
       这两步不能省：地址没定下来时 ble_gap_adv_start() 会失败。 */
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

    uint8_t addr[6] = {0};
    ble_hs_id_copy_addr(s_addr_type, addr, NULL);
    /* 倒序打印：BLE 的地址在空口上是小端，而所有工具（nRF Connect、bleak）
       显示的都是大端，这里跟工具一致，方便直接对照。 */
    ESP_LOGI(TAG, "BLE address %02x:%02x:%02x:%02x:%02x:%02x",
             addr[5], addr[4], addr[3], addr[2], addr[1], addr[0]);

    s_host_synced = true;
    ble_ota_advertise();
}

static void on_reset(int reason)
{
    /* 控制器复位：所有连接和 handle 都失效了。协议栈会自己再跑一次 on_sync，
       那时会重新广播，这里只需要把传输作废、状态清干净。 */
    ESP_LOGE(TAG, "host reset (reason=%d)", reason);
    s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
    s_host_synced = false;
    xfer_abort();
}

static void host_task(void *param)
{
    (void)param;
    /* 只在 nimble_port_stop() 之后才返回。 */
    nimble_port_run();
    nimble_port_freertos_deinit();
}

esp_err_t ble_ota_start(const ble_ota_sink_t *const *sinks)
{
    if (sinks == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    /* 校验在拷之前一次做完：一格缺回调就整个拒绝，而不是拷一半然后在
       某个 target 上运行时才炸。 */
    bool any = false;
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
        any = true;
    }
    if (!any) {
        ESP_LOGE(TAG, "no sink registered");
        return ESP_ERR_INVALID_ARG;
    }
    if (s_enabled) {
        return ESP_OK;
    }

    for (int i = 0; i < BLE_OTA_TARGET_COUNT; i++) {
        s_sink_valid[i] = (sinks[i] != NULL);
        if (s_sink_valid[i]) {
            s_sinks[i] = *sinks[i];
        }
    }

    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init failed: %s", esp_err_to_name(err));
        return err;
    }

    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.sync_cb  = on_sync;
    /* 刻意不设 store_status_cb / 不开 bonding：本协议不配对，没有密钥要存，
       也就不需要 ble_store_config_init()（那个函数在 NimBLE 的 store/config
       模块里，只有开了持久化才有意义）。 */

    int rc = ble_gatts_count_cfg(s_gatt_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "gatts_count_cfg failed (rc=%d)", rc);
        nimble_port_deinit();
        return ESP_FAIL;
    }
    rc = ble_gatts_add_svcs(s_gatt_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "gatts_add_svcs failed (rc=%d)", rc);
        nimble_port_deinit();
        return ESP_FAIL;
    }

    rc = ble_svc_gap_device_name_set(BLE_OTA_DEVICE_NAME);
    if (rc != 0) {
        ESP_LOGW(TAG, "device_name_set failed (rc=%d)", rc);
    }

    s_enabled = true;
    /* 起 host 任务。广播不在这里开——要等控制器 sync 完（on_sync）。 */
    nimble_port_freertos_init(host_task);
    return ESP_OK;
}

esp_err_t ble_ota_stop(void)
{
    if (!s_enabled) {
        return ESP_OK;
    }
    /* 先置 false：GAP 的 disconnect 回调会看这个标志决定要不要重新广播，
       不先关掉的话下面主动断连会立刻又把广播开起来。 */
    s_enabled = false;

    ble_gap_adv_stop();
    if (s_conn_handle != BLE_HS_CONN_HANDLE_NONE) {
        ble_gap_terminate(s_conn_handle, BLE_ERR_REM_USER_CONN_TERM);
    }

    /* nimble_port_stop() 让 host 任务里的 nimble_port_run() 返回，之后
       nimble_port_deinit() 才能安全地把控制器和协议栈的内存都还回去。
       顺序反了会 use-after-free。 */
    int rc = nimble_port_stop();
    if (rc != 0) {
        ESP_LOGE(TAG, "nimble_port_stop failed (rc=%d)", rc);
        return ESP_FAIL;
    }
    /* stop 成功已等待 host 的停止事件：不会再执行接收回调。
       不能提前 abort，否则调用者（如 LVGL）会释放 NimBLE 正在使用的
       s_chunk / sink handle。disconnect 回调可能已 abort，此处可重复调用。 */
    xfer_abort();
    esp_err_t err = nimble_port_deinit();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_deinit failed: %s", esp_err_to_name(err));
        return err;
    }

    s_host_synced = false;
    s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
    ESP_LOGI(TAG, "stopped, radio released");
    return ESP_OK;
}

bool ble_ota_is_enabled(void)
{
    return s_enabled;
}

bool ble_ota_is_connected(void)
{
    return s_conn_handle != BLE_HS_CONN_HANDLE_NONE;
}
