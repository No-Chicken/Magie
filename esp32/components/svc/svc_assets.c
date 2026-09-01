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
 */
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "svc_assets.h"
#include "svc_assets_internal.h"

#include "asset_store.h"
#include "esp_log.h"
#include "esp_partition.h"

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

    /* 落点 = 现有内容的末尾。asset_store_free_bytes() 算的是同一个边界，
       所以上面的 can_fit 和这里的 cursor 不会打架。 */
    s_bank_off = s_part->size - asset_store_free_bytes();

    /* 按声明长度一次擦完（向上取到扇区边界）。理由见文件头第 3 条。 */
    uint32_t erase_end = (s_bank_off + bank_bytes + 4095u) & ~4095u;
    if (erase_end > s_part->size) {
        erase_end = s_part->size;
    }
    uint32_t erase_from = s_bank_off & ~4095u;
    /* erase_from 向下取整可能碰到上一个 bank 的尾巴所在的扇区。这里不会：
       asset_store 让每个 bank 都按 64 对齐，而 free_bytes() 返回的边界同样是
       对齐过的 —— 但 64 对齐不等于 4096 对齐，所以还是要挡一下。 */
    if (erase_from < s_bank_off) {
        /* 落点在扇区中间：那个扇区里前半段是别人的数据，不能擦。改成从下一个
           扇区开始写，代价是浪费不到 4 KiB —— 比「为了省 4 KiB 去做读-改-写」
           简单得多，而 7 MB 的分区里这点浪费无关紧要。 */
        s_bank_off = erase_from + 4096u;
        erase_from = s_bank_off;
        erase_end  = (s_bank_off + bank_bytes + 4095u) & ~4095u;
        if (erase_end > s_part->size) {
            ESP_LOGE(TAG, "no room after sector align");
            return fail(ESP_ERR_NO_MEM);
        }
    }

    err = esp_partition_erase_range(s_part, erase_from, erase_end - erase_from);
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
 * 提交：把新 slot 追加到目录表，然后整表写回 0 号扇区。
 *
 * 顺序在这个函数里是全部要点：读旧表 -> 在内存里加一行 -> 擦 0 号扇区 -> 写回。
 * magic 随整表一起落地，所以「擦完还没写回」这个窗口里 flash 的状态是「没有素材」
 * ——退化成出厂空盘，固件本来就处理这个状态。窗口本身只有一次扇区写入的时间。
 *
 * 代价是这个窗口里掉电会丢掉**之前**的目录（bank 的字节还在，但没人引用了）。
 * 要消掉它得做双份表 + 序号（otadata 那套做法），而素材不是启动必需品、重传一次
 * 就能恢复，不值这个复杂度。固件升级那边是另一回事，那里 IDF 已经替我们做了。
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

    /* 旧表从内存里那份拿（asset_store_get），不重新读 flash：它就是 flash 的
       镜像，而重读一次除了多一次 I/O 没有任何区别。 */
    const asset_store_t *cur = asset_store_get();
    uint16_t count = cur->count;
    if (count >= ASSET_STORE_MAX_SLOTS) {
        /* begin 里查过一次，这里再查是因为两次之间可能插进了别的传输。 */
        return fail(ESP_ERR_NOT_FINISHED);
    }

    /* 整张表在栈上拼会占 1 KiB，而这里跑在 NimBLE host 任务的栈上（12 KB，
       finish 路径上固件那边还要用 8 KB 做验签）—— 走堆。 */
    uint8_t *tbl = calloc(1, ASSET_STORE_HDR_SIZE);
    if (tbl == NULL) {
        return fail(ESP_ERR_NO_MEM);
    }

    /* 头：magic 现在就填进内存里的这份，它要到最后一次 esp_partition_write
       才真的落 flash —— 整表一次写完，所以 magic 和它担保的内容是同时落地的。 */
    uint32_t magic = ASSET_STORE_MAGIC;
    uint16_t ver   = ASSET_STORE_VERSION;
    uint16_t nc    = (uint16_t)(count + 1);
    memcpy(tbl + 0, &magic, sizeof(magic));
    memcpy(tbl + 4, &ver,   sizeof(ver));
    memcpy(tbl + 6, &nc,    sizeof(nc));

    /* 已有的 slot 原样搬过去。 */
    for (uint16_t i = 0; i < count; i++) {
        uint8_t *sl = tbl + 12 + (size_t)i * ASSET_STORE_SLOT_SIZE;
        memcpy(sl + 0, &cur->slots[i].offset, sizeof(uint32_t));
        memcpy(sl + 4, &cur->slots[i].length, sizeof(uint32_t));
        sl[8] = cur->slots[i].kind;
        memcpy(sl + 10, cur->slots[i].name, ASSET_STORE_NAME_LEN);
    }

    /* 新的那一行。 */
    uint8_t *sl = tbl + 12 + (size_t)count * ASSET_STORE_SLOT_SIZE;
    memcpy(sl + 0, &s_bank_off, sizeof(uint32_t));
    memcpy(sl + 4, &bank_len,   sizeof(uint32_t));
    sl[8] = s_env[ENVELOPE_OFF_KIND];
    memcpy(sl + 10, s_env + ENVELOPE_OFF_NAME, ASSET_STORE_NAME_LEN);
    sl[10 + ASSET_STORE_NAME_LEN - 1] = '\0';

    esp_err_t err = esp_partition_erase_range(s_part, 0, 4096);
    if (err == ESP_OK) {
        err = esp_partition_write(s_part, 0, tbl, ASSET_STORE_HDR_SIZE);
    }
    free(tbl);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "table commit failed: %s", esp_err_to_name(err));
        return fail(err);
    }

    /* 重读一次，让 asset_store_get() 立刻反映新目录 —— 否则 UI 要等下次重启
       才看得到刚传进来的图。 */
    asset_store_init();

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_state = SVC_ASSETS_STATE_SUCCESS;
    s_err   = ESP_OK;
    xSemaphoreGive(s_lock);

    ESP_LOGI(TAG, "committed slot %u: '%s' %" PRIu32 " bytes at +0x%06" PRIx32,
             count, (const char *)(s_env + ENVELOPE_OFF_NAME),
             bank_len, s_bank_off);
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

static const ble_ota_sink_t s_sink = {
    .begin  = sink_begin,
    .write  = sink_write,
    .finish = sink_finish,
    .abort  = sink_abort,
    .ctx    = NULL,     /* 状态是本文件的 static，不需要 ctx */
};

const ble_ota_sink_t *svc_assets_sink(void)
{
    return &s_sink;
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
    esp_err_t err = asset_store_erase_all();
    if (err != ESP_OK) {
        return err;
    }
    /* 让内存里那份跟着变成空表，否则 UI 还会显示已经不存在的素材。 */
    asset_store_init();
    return ESP_OK;
}
