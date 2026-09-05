#include <string.h>

#include "gif_bank.h"
#include "esp_log.h"

static const char *TAG = "gif_bank";

/* Packed tables can be unaligned when the frame count is odd. */
static uint32_t table_u32(const void *table, uint16_t index)
{
    uint32_t value;
    memcpy(&value, (const uint8_t *)table + 4u * index, sizeof(value));
    return value;
}

/* 头字段用 memcpy 逐个取而不是往结构体上强转：mmap 出来的地址不保证满足
   u32 的自然对齐，而 flash 上的布局是紧凑的（u16 后面紧跟 u32），强转在
   Xtensa 上会踩对齐异常。memcpy 是编译期就能优化掉的写法，代价为零。 */
esp_err_t gif_bank_open(uint32_t offset, gif_bank_t *out)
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
    if (offset > part->size || part->size - offset < GIF_BANK_ALIGN) {
        return ESP_ERR_INVALID_ARG;
    }

    /* 整个分区一次 mmap，而不是只映射 bank 那一段：ESP32-S3 的 mmap 以 64 KiB
       的 MMU 页为单位，映射一段任意长度的区间最后也是按页对齐的，所以省不下
       地址空间；一次映射反倒让 offsets 表里的相对偏移可以直接加。 */
    const void *map = NULL;
    esp_partition_mmap_handle_t handle;
    esp_err_t err = esp_partition_mmap(part, 0, part->size,
                                       ESP_PARTITION_MMAP_DATA, &map, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "mmap failed: %s", esp_err_to_name(err));
        return err;
    }

    const uint8_t *p = (const uint8_t *)map + offset;
    uint32_t magic;
    memcpy(&magic, p, 4);
    if (magic != GIF_BANK_MAGIC) {
        /* 这不是故障：还没往分区里传过 GIF 时就是这个样子。用 INFO 而不是
           ERROR，免得出厂设备的日志里挂着一条看着像坏了的红字。 */
        ESP_LOGI(TAG, "no bank at +%u (magic 0x%08x)",
                 (unsigned)offset, (unsigned)magic);
        esp_partition_munmap(handle);
        return ESP_ERR_NOT_FOUND;
    }

    uint16_t ver, fmt, frames, w, h, stride;
    uint32_t max_enc;
    memcpy(&ver,    p + 4,  2);
    memcpy(&fmt,    p + 6,  2);
    memcpy(&frames, p + 8,  2);
    memcpy(&w,      p + 10, 2);
    memcpy(&h,      p + 12, 2);
    memcpy(&stride, p + 14, 2);
    memcpy(&max_enc, p + 16, 4);

    if (ver != GIF_BANK_VERSION) {
        ESP_LOGE(TAG, "bank v%u, expected v%u", ver, GIF_BANK_VERSION);
        esp_partition_munmap(handle);
        return ESP_ERR_INVALID_VERSION;
    }
    if (!frames || !w || !h || stride < (uint32_t)w * 2 || !max_enc) {
        ESP_LOGE(TAG, "bad header: %ux%u stride%u f%u enc%u",
                 w, h, stride, frames, (unsigned)max_enc);
        esp_partition_munmap(handle);
        return ESP_ERR_INVALID_VERSION;
    }
    if (fmt != GIF_BANK_FMT_MJPEG && fmt != GIF_BANK_FMT_ZLIB565) {
        ESP_LOGE(TAG, "unknown format %u", fmt);
        esp_partition_munmap(handle);
        return ESP_ERR_NOT_SUPPORTED;
    }

    uint32_t hdr_len = 20u + 2u * frames + 4u * frames + 4u * frames;
    uint32_t pad = (GIF_BANK_ALIGN - (hdr_len % GIF_BANK_ALIGN)) % GIF_BANK_ALIGN;

    /* Validate the complete table before reading any entries. Subtraction
       keeps corrupt offsets/lengths from wrapping past the partition end. */
    uint32_t remaining = part->size - offset;
    uint32_t payload_offset = hdr_len + pad;
    if (payload_offset > remaining) {
        esp_partition_munmap(handle);
        return ESP_ERR_INVALID_SIZE;
    }
    uint32_t payload_bytes = remaining - payload_offset;
    const uint8_t *offsets = p + 20u + 2u * frames;
    const uint8_t *lengths = offsets + 4u * frames;
    for (uint16_t i = 0; i < frames; i++) {
        uint32_t frame_offset = table_u32(offsets, i);
        uint32_t frame_length = table_u32(lengths, i);
        if (!frame_length || frame_length > max_enc ||
            frame_offset > payload_bytes ||
            frame_length > payload_bytes - frame_offset) {
            ESP_LOGE(TAG, "frame %u exceeds bank or scratch bounds", i);
            esp_partition_munmap(handle);
            return ESP_ERR_INVALID_SIZE;
        }
    }

    out->mmap_handle = handle;
    out->mmap_base   = map;
    out->delays_ms   = (const uint16_t *)(p + 20);
    out->offsets     = (const uint32_t *)(p + 20 + 2u * frames);
    out->lengths     = (const uint32_t *)(p + 20 + 2u * frames + 4u * frames);
    out->payload     = p + hdr_len + pad;
    out->fmt         = fmt;
    out->frames      = frames;
    out->width       = w;
    out->height      = h;
    out->stride      = stride;
    out->max_enc     = max_enc;
    out->frame_bytes = (uint32_t)h * stride;

    /* Bounds cannot prove payload completeness: the writer must publish the
       bank magic only after committing all frame data. */

    ESP_LOGI(TAG, "bank@%u: fmt%u %ux%u %u frames, enc max %u B, dec %u B, "
                  "loop %u ms",
             (unsigned)offset, fmt, w, h, frames, (unsigned)max_enc,
             (unsigned)out->frame_bytes, (unsigned)gif_bank_loop_ms(out));
    return ESP_OK;
}

void gif_bank_close(gif_bank_t *bank)
{
    if (!bank || !bank->mmap_base) {
        return;
    }
    esp_partition_munmap(bank->mmap_handle);
    memset(bank, 0, sizeof(*bank));
}

const uint8_t *gif_bank_frame(const gif_bank_t *bank, uint16_t idx,
                              uint32_t *len_out)
{
    if (!bank || !bank->payload || idx >= bank->frames) {
        return NULL;
    }
    if (len_out) {
        *len_out = table_u32(bank->lengths, idx);
    }
    return bank->payload + table_u32(bank->offsets, idx);
}

uint16_t gif_bank_delay_ms(const gif_bank_t *bank, uint16_t idx)
{
    if (!bank || !bank->delays_ms || idx >= bank->frames) {
        return 0;
    }
    uint16_t delay;
    memcpy(&delay, (const uint8_t *)bank->delays_ms + 2u * idx, sizeof(delay));
    return delay;
}

uint32_t gif_bank_loop_ms(const gif_bank_t *bank)
{
    if (!bank || !bank->delays_ms) {
        return 0;
    }
    uint32_t sum = 0;
    for (uint16_t i = 0; i < bank->frames; i++) {
        sum += gif_bank_delay_ms(bank, i);
    }
    return sum;
}
