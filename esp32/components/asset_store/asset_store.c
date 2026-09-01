#include <stdlib.h>
#include <string.h>

#include "asset_store.h"
#include "esp_log.h"
#include "esp_partition.h"

static const char *TAG = "asset_store";

/* 表的字段用 memcpy 逐个取，理由和 gif_bank.c 一样：flash 上的布局是紧凑的
   （u8 后面紧跟 char[48]，再往后 slot 之间没有为 u32 对齐留空），往结构体上
   强转在 Xtensa 上会踩对齐异常。缓冲区本身对齐也救不了：slot 里的 u32 字段
   相对表头的偏移就不是 4 的倍数。 */
esp_err_t asset_store_open(asset_store_t *out)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));

    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "storage");
    if (!part) {
        ESP_LOGE(TAG, "no storage partition");
        return ESP_ERR_NOT_FOUND;
    }

    /* 1 KiB 走堆而不是栈：调用点在 app_main 里，而 CONFIG_ESP_MAIN_TASK_STACK_SIZE
       是 3584 —— 一个 1 KiB 的局部数组就占掉 29%，再叠上 esp_partition_read 和
       下面那些 ESP_LOGI 的 vsnprintf 就没什么余量了。这个函数开机只调一次，
       malloc/free 的代价无所谓，换掉一整类「开机偶发爆栈」的可能。 */
    uint8_t *hdr = malloc(ASSET_STORE_HDR_SIZE);
    if (!hdr) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = esp_partition_read(part, 0, hdr, ASSET_STORE_HDR_SIZE);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "read failed: %s", esp_err_to_name(err));
        free(hdr);
        return err;
    }

    uint32_t magic;
    memcpy(&magic, hdr, 4);
    if (magic != ASSET_STORE_MAGIC) {
        /* 出厂状态，不是故障 —— 和 gif_bank_open() 一样用 INFO，免得日志里挂
           一条看着像坏了的红字。 */
        ESP_LOGI(TAG, "no asset table (magic 0x%08x)", (unsigned)magic);
        err = ESP_ERR_NOT_FOUND;
        goto out_free;
    }

    uint16_t ver, count;
    memcpy(&ver,   hdr + 4, 2);
    memcpy(&count, hdr + 6, 2);

    if (ver != ASSET_STORE_VERSION) {
        ESP_LOGE(TAG, "table v%u, expected v%u", ver, ASSET_STORE_VERSION);
        err = ESP_ERR_INVALID_VERSION;
        goto out_free;
    }
    if (count == 0 || count > ASSET_STORE_MAX_SLOTS) {
        ESP_LOGE(TAG, "bad slot count %u", count);
        err = ESP_ERR_INVALID_VERSION;
        goto out_free;
    }

    for (uint16_t i = 0; i < count; i++) {
        const uint8_t *s = hdr + 12 + (uint32_t)i * ASSET_STORE_SLOT_SIZE;
        asset_slot_t *dst = &out->slots[i];

        memcpy(&dst->offset, s + 0, 4);
        memcpy(&dst->length, s + 4, 4);
        dst->kind = s[8];
        memcpy(dst->name, s + 10, ASSET_STORE_NAME_LEN);
        /* 表里的 name 理论上是 NUL 结尾的，但那是写入侧的承诺，而这块 flash
           可能是别人写的。强制截断，免得后面每个 %s 都成了越界读。 */
        dst->name[ASSET_STORE_NAME_LEN - 1] = '\0';

        /* 每个 slot 自己的范围检查。放这里而不是留给 gif_bank_open()：一个
           offset 越界的 slot 会让 gif_bank_open() 去 mmap 分区外的地址，那时
           报出来的错是 mmap 失败，离真正的原因（表坏了）很远。 */
        if (dst->length == 0 ||
            dst->offset < ASSET_STORE_HDR_SIZE ||
            dst->offset > part->size ||
            dst->length > part->size - dst->offset) {
            ESP_LOGE(TAG, "slot %u out of range: off %u len %u (part %u)",
                     i, (unsigned)dst->offset, (unsigned)dst->length,
                     (unsigned)part->size);
            memset(out, 0, sizeof(*out));
            err = ESP_ERR_INVALID_SIZE;
            goto out_free;
        }
        if (dst->kind != ASSET_KIND_IMAGE && dst->kind != ASSET_KIND_ANIM) {
            ESP_LOGE(TAG, "slot %u unknown kind %u", i, dst->kind);
            memset(out, 0, sizeof(*out));
            err = ESP_ERR_INVALID_VERSION;
            goto out_free;
        }
    }

    out->count = count;

    ESP_LOGI(TAG, "%u assets:", count);
    for (uint16_t i = 0; i < count; i++) {
        const asset_slot_t *s = &out->slots[i];
        ESP_LOGI(TAG, "  [%u] %-20s %s +0x%06x %u KiB", i, s->name,
                 s->kind == ASSET_KIND_IMAGE ? "img " : "anim",
                 (unsigned)s->offset, (unsigned)(s->length / 1024));
    }

out_free:
    free(hdr);
    return err;
}

const asset_slot_t *asset_store_nth_of_kind(const asset_store_t *store,
                                            asset_kind_t kind, uint16_t n)
{
    if (!store) {
        return NULL;
    }
    uint16_t seen = 0;
    for (uint16_t i = 0; i < store->count; i++) {
        if (store->slots[i].kind != (uint8_t)kind) {
            continue;
        }
        if (seen == n) {
            return &store->slots[i];
        }
        seen++;
    }
    return NULL;
}

uint16_t asset_store_count_of_kind(const asset_store_t *store,
                                   asset_kind_t kind)
{
    if (!store) {
        return 0;
    }
    uint16_t n = 0;
    for (uint16_t i = 0; i < store->count; i++) {
        if (store->slots[i].kind == (uint8_t)kind) {
            n++;
        }
    }
    return n;
}

/* 单例。open 失败时它就保持全零（count = 0），所有查询函数对空表的行为已经是
   「什么都没有」，所以 get() 的调用方不需要区分「没调过 init」和「盘是空的」。 */
static asset_store_t s_store;

esp_err_t asset_store_init(void)
{
    return asset_store_open(&s_store);
}

const asset_store_t *asset_store_get(void)
{
    return &s_store;
}

/* 分区句柄查一次记下来。asset_store_open() 里没这么做是因为它开机只跑一次，
   而下面这些容量查询在蓝牙传输的 START 阶段会被调到，没必要每次都遍历分区表。 */
static const esp_partition_t *storage_part(void)
{
    static const esp_partition_t *s_part;
    if (!s_part) {
        s_part = esp_partition_find_first(
            ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "storage");
    }
    return s_part;
}

uint32_t asset_store_total_bytes(void)
{
    const esp_partition_t *part = storage_part();
    return part ? part->size : 0;
}

uint32_t asset_store_free_bytes(void)
{
    uint32_t total = asset_store_total_bytes();
    if (!total) {
        return 0;
    }

    /* 空表时可写的起点是表尾，不是 0 —— 前 1 KiB 是目录自己的地盘。 */
    uint32_t end = ASSET_STORE_HDR_SIZE;
    for (uint16_t i = 0; i < s_store.count; i++) {
        uint32_t slot_end = s_store.slots[i].offset + s_store.slots[i].length;
        if (slot_end > end) {
            end = slot_end;
        }
    }
    /* 取所有 slot 末尾的最大值而不是「最后一个 slot 的末尾」：表里的顺序和
       flash 上的排列顺序在格式上并没有绑定，pack_assets.py 恰好是顺序写的，
       但蓝牙侧将来可能复用空洞。取 max 对两种情况都对。 */

    /* 下一个 bank 要 64 对齐，那几个字节写不了东西，别算进可用量。 */
    end += (ASSET_STORE_ALIGN - 1);
    end &= ~(uint32_t)(ASSET_STORE_ALIGN - 1);

    return end >= total ? 0 : total - end;
}

uint16_t asset_store_free_slots(void)
{
    return s_store.count >= ASSET_STORE_MAX_SLOTS
               ? 0 : (uint16_t)(ASSET_STORE_MAX_SLOTS - s_store.count);
}

esp_err_t asset_store_can_fit(uint32_t bank_bytes)
{
    if (asset_store_free_slots() == 0) {
        ESP_LOGW(TAG, "slot table full (%u/%u)", s_store.count,
                 ASSET_STORE_MAX_SLOTS);
        return ESP_ERR_NOT_FINISHED;
    }
    uint32_t avail = asset_store_free_bytes();
    if (bank_bytes > avail) {
        ESP_LOGW(TAG, "need %u KiB, have %u KiB",
                 (unsigned)(bank_bytes / 1024), (unsigned)(avail / 1024));
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t asset_store_erase_all(void)
{
    const esp_partition_t *part = storage_part();
    if (!part) {
        return ESP_ERR_NOT_FOUND;
    }
    /* 一个扇区就够：magic 在最前面，它不对就等于「没有素材」。后面的 payload
       留着不管，下次写入会覆盖 —— 擦 7 MB 要好几秒，而且毫无必要。
       扇区大小写死 4096 而不是引 SPI_FLASH_SEC_SIZE：那个宏在 spi_flash 组件的
       头里，为一个常数把整个 spi_flash 加进 REQUIRES 不值得，而 esp_partition
       的擦除粒度本来就是架构固定的 4 KiB。 */
    esp_err_t err = esp_partition_erase_range(part, 0, 4096);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "erase failed: %s", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "asset table erased (back to factory-empty)");
    return ESP_OK;
}
