/*
 * svc_assets —— 蓝牙传进来的素材的所有者。实现。
 *
 * 设计说明在 include/svc_assets.h 顶部；这里只记实现层面的三个决定。
 *
 * ── 1. 信封：name 和 kind 从哪来 ──────────────────────────────────────────
 * START 只带总长度和 target，没有地方放「这张图叫什么、是图还是动画」。三条路：
 * 加新 opcode、扩 START、或者让对端在 bank 前面加一小段头。选第三个：
 *
 *  - 加 opcode 会让「一次素材传输」变成两条命令的状态机，中间断了要处理半个状态。
 *  - 扩 START 会把 48 字节的名字塞进 control 特征，而那条命令现在是 6 字节，
 *    且 ble_ota.c 的命令缓冲是按最长命令（VERIFY，9 字节）开的定长数组。
 *  - 信封走 data 特征，和 payload 同一条路、同一套 CRC 和重传。协议层一个字节
 *    都不用改，失败语义也和 bank 本身完全一致。
 *
 * 代价是接收侧要把前 SVC_ASSETS_ENVELOPE_SIZE 个字节从流里剥掉再写 flash。
 *
 * ── 2. 边收边写，不在 RAM 里攒整个 bank ───────────────────────────────────
 * 一个 466² 静态图的 bank 约 90 KiB，动画能到几百 KiB，而 PSRAM 里已经常驻着
 * 1.27 MB 壁纸。攒完再写没有任何好处：ble_ota 已经保证交上来的每一块都过了 CRC，
 * 所以「写进去的字节是错的」这条路不存在。真正需要防的是「只写了一半」，而那个
 * 由「表最后才提交」解决（见头文件），不需要额外的内存。
 *
 * ── 3. 擦除在 begin 里一次做完 ────────────────────────────────────────────
 * esp_partition_write 要求目标区域已擦除，而擦除粒度是 4 KiB。边写边擦会让每
 * 32 KB 的块里混进几次擦除，把 sink 时间变得忽高忽低（ble_ota 的统计正是靠 sink
 * 时间稳定才能看出瓶颈在哪）。START 已经声明了总长度，所以在 begin 里按声明长度
 * 一次擦完，之后每块都是纯写入。
 *
 * 声明长度不可信怎么办：write 里仍然逐块检查有没有超出擦好的范围，超了就报错 ——
 * 对端谎报长度的结果是传输失败，而不是写到别人的地盘上。
 *
 * ── 4. 落点由 asset_store_alloc() 挑，不是「追加到末尾」──────────────────
 * 支持删除单个素材之后，「末尾」不再是唯一的空处：删掉中间一个会留下一个洞，而
 * 一直追加到末尾就等于那块空间永远收不回来。所以落点交给 asset_store_alloc()
 * （best-fit 挑洞，见 asset_store.h），这里只负责在它给出的区间里擦和写。
 *
 * 表的写回也一起交出去了（asset_store_commit）：那段「读整个 0 号扇区 -> 改表 ->
 * 擦 -> 分两趟写、magic 最后落地」的逻辑，删除路径需要一模一样的一份，留在这里
 * 就得有两份。
 */
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "svc_assets.h"
#include "svc_assets_internal.h"

#include "app_bridge.h"
#include "asset_store.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_timer.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "svc_assets";

/* 信封：对端在 bank 字节之前先发这一段。
   固定 64 字节而不是紧凑排布，是为了让后面的 bank 起点也落在 64 的倍数上 ——
   和 asset_store 里 bank 之间的对齐粒度一致，读的时候不用做额外换算。 */
#define SVC_ASSETS_ENVELOPE_MAGIC   (0x564e4545u)   /* "EENV" 小端 */
#define SVC_ASSETS_ENVELOPE_SIZE    (64u)

/*
 *   offset  0   magic   u32 = "EENV"
 *           4   kind    u8    asset_kind_t：1 = 静态图, 2 = 动画
 *           5   pad     u8[3]
 *           8   name    char[48]  UTF-8，补零
 *          56   pad     u8[8]
 */
#define ENVELOPE_OFF_KIND   (4u)
#define ENVELOPE_OFF_NAME   (8u)

static SemaphoreHandle_t s_lock;
static bool s_ready;

/* 一次传输的状态。被 NimBLE host 任务写（sink 回调都在那里跑）、被 LVGL 任务读
   （status_get），所以每一处访问都要拿 s_lock。 */
static svc_assets_state_t s_state;
static uint32_t s_received;      /*!< 已写进 flash 的 bank 字节数（不含信封） */
static uint32_t s_total;         /*!< 对端声明的总长度（含信封） */
static esp_err_t s_err;
static int64_t s_started_us;

/* 本次传输的落点。begin 里算好，write 里递增游标。 */
static const esp_partition_t *s_part;
static uint32_t s_bank_off;      /*!< bank 在分区里的起始偏移 */
static uint32_t s_write_cursor;  /*!< 下一个字节写到哪 */
static uint32_t s_erased_end;    /*!< 已擦除到哪（不含） */

/* 信封还没收满时先攒在这里。第一块的前 64 字节。 */
static uint8_t  s_env[SVC_ASSETS_ENVELOPE_SIZE];
static uint32_t s_env_len;

static bool ensure_ready(void)
{
    if (!s_ready) {
        s_lock = xSemaphoreCreateMutex();
        if (s_lock == NULL) {
            ESP_LOGE(TAG, "mutex alloc failed");
            return false;
        }
        s_ready = true;
    }
    return true;
}

/* 失败收尾：只改内存状态。flash 上那段半个 bank 不用管 —— 目录没提交，没人引用
   它，下一次传输会覆盖。 */
static void fail_locked(esp_err_t err)
{
    s_state = SVC_ASSETS_STATE_FAILED;
    s_err   = err;
}

/* 同上，自己取锁。给不在锁内的调用点用（begin/write 的各个校验分支）。 */
static esp_err_t fail(esp_err_t err)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    fail_locked(err);
    xSemaphoreGive(s_lock);
    return err;
}

/* ---------------- sink 回调（都在 NimBLE host 任务里跑） ---------------- */

static esp_err_t sink_begin(void *ctx, uint32_t total_len)
{
    (void)ctx;
    if (!ensure_ready()) {
        return ESP_ERR_NO_MEM;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_started_us = esp_timer_get_time();
    s_state = SVC_ASSETS_STATE_RECEIVING;
    s_received = 0;
    s_total = total_len;
    s_err = ESP_OK;
    xSemaphoreGive(s_lock);

    /* begin 的每条失败路径都要自己记下原因：ble_ota 在 begin 失败时不会调 abort
       （它的契约是「begin 没成功就不该 abort」），所以没有别的地方会写状态。不写
       的话 UI 上留着的是**上一次**传输的状态 —— 最坏情况是新传输被拒了，屏幕上
       却还是上一张图的「成功」。 */
    if (total_len <= SVC_ASSETS_ENVELOPE_SIZE) {
        /* 连信封都装不满，更没有 bank。0（未知长度）也走这条：本模块必须先知道
           总长度才能擦除，所以不支持流式未知长度。 */
        ESP_LOGE(TAG, "bad total length %" PRIu32, total_len);
        return fail(ESP_ERR_INVALID_SIZE);
    }
    uint32_t bank_bytes = total_len - SVC_ASSETS_ENVELOPE_SIZE;

    /* 容量在收第一个字节之前就查 —— 传到一半才发现放不下是最差的失败方式
       （编码在手机侧，传输要几十秒）。两种「满」的错误码不同，对端据此提示用户。 */
    esp_err_t err = asset_store_can_fit(bank_bytes);
    if (err != ESP_OK) {
        return fail(err);
    }

    s_part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "storage");
    if (s_part == NULL) {
        return fail(ESP_ERR_NOT_FOUND);
    }

    /* 落点交给 asset_store：它按 best-fit 挑一个装得下的洞，没有洞才用尾部剩余。
       返回的 [off, limit) 已经按扇区对齐过，所以擦这个范围永远碰不到别的 bank
       或目录表 —— 这里不需要再做任何对齐修正。 */
    uint32_t off = 0, limit = 0;
    err = asset_store_alloc(bank_bytes, &off, &limit);
    if (err != ESP_OK) {
        return fail(err);
    }
    s_bank_off = off;

    /* 只擦要用到的那部分，不是整个洞：洞可能是几 MB 的尾部剩余，而擦除是同步的
       （整个素材分区要好几秒），那期间对端已经在等 START 的 ACK 了。 */
    uint32_t erase_end = (s_bank_off + bank_bytes + 4095u) & ~4095u;
    if (erase_end > limit) {
        /* 对齐后超出洞的末尾。alloc 保证 limit - off >= bank_bytes 且两端都在
           扇区边界上，所以这条走不到 —— 留着是因为越界擦除会打坏邻居的 bank，
           而那种损坏要到播放时才暴露。 */
        ESP_LOGE(TAG, "erase end 0x%06" PRIx32 " past hole limit 0x%06" PRIx32,
                 erase_end, limit);
        return fail(ESP_ERR_NO_MEM);
    }

    err = esp_partition_erase_range(s_part, s_bank_off, erase_end - s_bank_off);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "erase failed: %s", esp_err_to_name(err));
        return fail(err);
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_state        = SVC_ASSETS_STATE_RECEIVING;
    s_received     = 0;
    s_total        = total_len;
    s_err          = ESP_OK;
    s_write_cursor = s_bank_off;
    s_erased_end   = erase_end;
    s_env_len      = 0;
    xSemaphoreGive(s_lock);

    ESP_LOGI(TAG, "receiving %" PRIu32 " bytes -> +0x%06" PRIx32,
             bank_bytes, s_bank_off);
    return ESP_OK;
}

static esp_err_t sink_write(void *ctx, const void *data, size_t len)
{
    (void)ctx;
    const uint8_t *p = data;

    /* 先把信封剥出来。它只占第一块的前 64 字节，但用 while 而不是 if：
       理论上对端可以把块切得比信封还小（协议没禁止），那时信封会跨块到达。 */
    if (s_env_len < SVC_ASSETS_ENVELOPE_SIZE) {
        uint32_t need = SVC_ASSETS_ENVELOPE_SIZE - s_env_len;
        uint32_t take = (len < need) ? (uint32_t)len : need;
        memcpy(s_env + s_env_len, p, take);
        s_env_len += take;
        p   += take;
        len -= take;

        if (s_env_len == SVC_ASSETS_ENVELOPE_SIZE) {
            uint32_t magic;
            memcpy(&magic, s_env, sizeof(magic));
            if (magic != SVC_ASSETS_ENVELOPE_MAGIC) {
                ESP_LOGE(TAG, "bad envelope magic 0x%08" PRIx32, magic);
                /* 自己记下失败原因再返回。返回非 ESP_OK 会让 ble_ota 走
                   xfer_abort() -> 我们的 abort 回调，而那里只认得「传输中途没了」
                   这一种原因；不先写下真正的错误码，UI 上看到的就会是
                   ESP_ERR_INVALID_STATE，把「信封不对」说成「状态不对」。 */
                return fail(ESP_ERR_INVALID_ARG);
            }
            uint8_t kind = s_env[ENVELOPE_OFF_KIND];
            if (kind != ASSET_KIND_IMAGE && kind != ASSET_KIND_ANIM) {
                /* 挡住的理由：表里出现谁都不认的 kind，之后每次枚举都要处理一个
                   无意义的 slot，而 nth_of_kind() 对它永远不匹配 —— 一个存着但
                   看不见的素材。 */
                ESP_LOGE(TAG, "unknown kind %u", kind);
                return fail(ESP_ERR_INVALID_ARG);
            }
            /* 名字不做校验：它只进日志和将来的选择 UI。末尾强制补 0，
               免得对端发一个不带结尾的 48 字节把后面的读越界。 */
            s_env[SVC_ASSETS_ENVELOPE_SIZE - 1] = '\0';
            ESP_LOGI(TAG, "envelope: kind %u, name '%s'", kind,
                     (const char *)(s_env + ENVELOPE_OFF_NAME));
        }
        if (len == 0) {
            return ESP_OK;
        }
    }

    /* 对端谎报长度的兜底：不许写出擦好的范围。 */
    if (s_write_cursor + len > s_erased_end) {
        ESP_LOGE(TAG, "write past erased range (cursor 0x%06" PRIx32
                 " + %u > 0x%06" PRIx32 ")",
                 s_write_cursor, (unsigned)len, s_erased_end);
        return fail(ESP_ERR_INVALID_SIZE);
    }

    esp_err_t err = esp_partition_write(s_part, s_write_cursor, p, len);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "write failed at 0x%06" PRIx32 ": %s",
                 s_write_cursor, esp_err_to_name(err));
        return fail(err);
    }

    s_write_cursor += len;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_received += len;
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

/*
 * 提交：把新 slot 登记进目录。
 *
 * 表的写回全在 asset_store_commit() 里（原子性、读整扇区、magic 最后落地那一套），
 * 这里只做本模块能判断的三件事：信封收满了吗、bank 有没有字节、以及把信封里的
 * kind/name 交出去。删除路径要用同样的写回逻辑，所以它不该留在这个文件里。
 */
static esp_err_t sink_finish(void *ctx)
{
    (void)ctx;

    if (s_env_len < SVC_ASSETS_ENVELOPE_SIZE) {
        ESP_LOGE(TAG, "finish before envelope complete");
        return fail(ESP_ERR_INVALID_STATE);
    }

    uint32_t bank_len = s_write_cursor - s_bank_off;
    if (bank_len == 0) {
        ESP_LOGE(TAG, "finish with empty bank");
        return fail(ESP_ERR_INVALID_SIZE);
    }

    /* 与快照和所有删除入口共用锁；不能让读取撞上 commit 重建单例目录。 */
    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t err = asset_store_commit(
        s_bank_off, bank_len, (asset_kind_t)s_env[ENVELOPE_OFF_KIND],
        (const char *)(s_env + ENVELOPE_OFF_NAME));
    if (err != ESP_OK) {
        fail_locked(err);
        xSemaphoreGive(s_lock);
        return err;
    }

    s_state = SVC_ASSETS_STATE_SUCCESS;
    s_err   = ESP_OK;
    xSemaphoreGive(s_lock);

    /* 目录已经落盘，告诉显示素材的页面重读。放在解锁之后：投递会同步走到
       UI 的 handler，那边要取显示锁，不该在持有本模块的锁时进去。 */
    app_event_post(APP_EVT_ASSETS_CHANGED, NULL, 0);
    return ESP_OK;
}

static void sink_abort(void *ctx)
{
    (void)ctx;
    if (!s_ready) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    /* 已经成功提交之后再收到 abort（对端断连）不该把状态改回失败：目录已经落地，
       这次传输确实成功了。 */
    if (s_state == SVC_ASSETS_STATE_RECEIVING) {
        fail_locked(ESP_ERR_INVALID_STATE);
        ESP_LOGW(TAG, "aborted after %" PRIu32 " bytes", s_received);
    }
    s_env_len = 0;
    xSemaphoreGive(s_lock);
}

/* ERASE 的接收方。ble_ota 保证传输进行中不会调到这里。

   状态一并复位成 IDLE：清空之后 UI 上不该还挂着上一次传输的「成功」——那条消息
   指的素材已经不存在了。 */
static esp_err_t sink_erase_all(void *ctx)
{
    (void)ctx;
    esp_err_t err = svc_assets_erase_all();
    if (err != ESP_OK) {
        return fail(err);
    }
    if (ensure_ready()) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_state    = SVC_ASSETS_STATE_IDLE;
        s_received = 0;
        s_total    = 0;
        s_err      = ESP_OK;
        xSemaphoreGive(s_lock);
    }
    ESP_LOGI(TAG, "all assets erased");
    return ESP_OK;
}

static const ble_ota_sink_t s_sink = {
    .begin     = sink_begin,
    .write     = sink_write,
    .finish    = sink_finish,
    .abort     = sink_abort,
    .erase_all = sink_erase_all,
    .ctx       = NULL,     /* 状态是本文件的 static，不需要 ctx */
};

const ble_ota_sink_t *svc_assets_sink(void)
{
    /* 在启动 NimBLE 前初始化，避免 UI 快照读取与首次 begin 竞争初始化。 */
    return ensure_ready() ? &s_sink : NULL;
}

/* ---------------- 对外接口 ---------------- */

esp_err_t svc_assets_status_get(svc_assets_status_t *out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_ready) {
        /* 还没传过任何东西。调用方是画页面的代码，给它一个能直接用的值。 */
        *out = (svc_assets_status_t){ .state = SVC_ASSETS_STATE_IDLE };
        return ESP_OK;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = (svc_assets_status_t){
        .state    = s_state,
        .started_us = s_started_us,
        .received = s_received,
        .total    = s_total > SVC_ASSETS_ENVELOPE_SIZE
                        ? s_total - SVC_ASSETS_ENVELOPE_SIZE : 0,
        .err      = s_err,
    };
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

esp_err_t svc_assets_erase_all(void)
{
    if (!ensure_ready()) {
        return ESP_ERR_NO_MEM;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_state == SVC_ASSETS_STATE_RECEIVING) {
        xSemaphoreGive(s_lock);
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = asset_store_erase_all();
    if (err != ESP_OK) {
        xSemaphoreGive(s_lock);
        return err;
    }
    /* 让内存里那份跟着变成空表，否则 UI 还会显示已经不存在的素材。 */
    asset_store_init();
    xSemaphoreGive(s_lock);
    app_event_post(APP_EVT_ASSETS_CHANGED, NULL, 0);
    return ESP_OK;
}

esp_err_t svc_assets_directory_get(asset_store_t *out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!ensure_ready()) {
        return ESP_ERR_NO_MEM;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = *asset_store_get();
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

/* 调用方已经持锁；busy 检查、身份定位和落盘必须属于同一次操作。 */
static esp_err_t delete_locked(uint16_t index)
{
    if (s_state == SVC_ASSETS_STATE_RECEIVING) {
        return ESP_ERR_INVALID_STATE;
    }
    bool last = asset_store_get()->count == 1;
    esp_err_t err = asset_store_delete(index);
    if (err == ESP_OK && last) {
        /* 底层删除最后一项只擦 magic；主动重读才能把内存目录也变为空表。 */
        err = asset_store_init();
        if (err == ESP_ERR_NOT_FOUND) {
            err = ESP_OK;
        }
    }
    return err;
}

static esp_err_t delete_unlock_and_notify(esp_err_t err)
{
    xSemaphoreGive(s_lock);
    if (err == ESP_OK) {
        app_event_post(APP_EVT_ASSETS_CHANGED, NULL, 0);
    }
    return err;
}

esp_err_t svc_assets_delete(uint16_t index)
{
    if (!ensure_ready()) {
        return ESP_ERR_NO_MEM;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    return delete_unlock_and_notify(delete_locked(index));
}

esp_err_t svc_assets_delete_slot(const asset_slot_t *expected)
{
    if (expected == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!ensure_ready()) {
        return ESP_ERR_NO_MEM;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t err = ESP_ERR_NOT_FOUND;
    if (s_state == SVC_ASSETS_STATE_RECEIVING) {
        err = ESP_ERR_INVALID_STATE;
    } else {
        const asset_store_t *store = asset_store_get();
        for (uint16_t i = 0; i < store->count; i++) {
            const asset_slot_t *slot = &store->slots[i];
            if (slot->offset == expected->offset && slot->length == expected->length &&
                slot->kind == expected->kind &&
                memcmp(slot->name, expected->name, ASSET_STORE_NAME_LEN) == 0) {
                err = delete_locked(i);
                break;
            }
        }
    }
    return delete_unlock_and_notify(err);
}

esp_err_t svc_assets_delete_nth_of_kind(asset_kind_t kind, uint16_t n)
{
    if (!ensure_ready()) {
        return ESP_ERR_NO_MEM;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t err;
    if (s_state == SVC_ASSETS_STATE_RECEIVING) {
        err = ESP_ERR_INVALID_STATE;
    } else {
        uint16_t idx = asset_store_index_of_kind(asset_store_get(), kind, n);
        err = idx == UINT16_MAX ? ESP_ERR_NOT_FOUND : delete_locked(idx);
    }
    return delete_unlock_and_notify(err);
}

esp_err_t svc_assets_capacity_get(svc_assets_capacity_t *out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!ensure_ready()) {
        return ESP_ERR_NO_MEM;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = (svc_assets_capacity_t){
        .total        = asset_store_total_bytes(),
        .free_total   = asset_store_free_bytes(),
        .free_largest = asset_store_largest_free_block(),
        .used_slots   = asset_store_get()->count,
        .max_slots    = ASSET_STORE_MAX_SLOTS,
    };
    xSemaphoreGive(s_lock);
    return ESP_OK;
}
