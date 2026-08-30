#include <string.h>

#include "gif_player.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_jpeg_dec.h"
#include "zlib.h"

static const char *TAG = "gif_player";

esp_err_t gif_player_open(gif_player_t *p, uint32_t offset)
{
    if (!p) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(p, 0, sizeof(*p));

    esp_err_t err = gif_bank_open(offset, &p->bank);
    if (err != ESP_OK) {
        return err;
    }

    /* 帧缓冲必须 PSRAM：320² 是 200 KiB，466² 是 424 KiB，内部 RAM 最大的
       连续块实测只有 ~38 KiB。
       16 字节对齐是 esp_jpeg_dec.h 对 outbuf 的硬要求；不对齐的表现是
       JPEG_ERR_INVALID_PARAM，而那个错误码有好几种成因，不值得靠猜排除。 */
    p->frame_buf = heap_caps_aligned_alloc(16, p->bank.frame_bytes,
                                           MALLOC_CAP_SPIRAM);

    /* scratch 只有几十 KB，优先内部 RAM：JPEG 解码器会反复随机回读输入缓冲，
       放 PSRAM 的话它的访问延迟会直接算进解码时间。装不下就退回 PSRAM 并
       告警——能跑，只是慢，比开不起来好。 */
    p->scratch = heap_caps_aligned_alloc(16, p->bank.max_enc,
                                         MALLOC_CAP_INTERNAL);
    if (!p->scratch) {
        ESP_LOGW(TAG, "scratch %u B not in internal RAM, using PSRAM "
                      "(decode will be slower)", (unsigned)p->bank.max_enc);
        p->scratch = heap_caps_aligned_alloc(16, p->bank.max_enc,
                                            MALLOC_CAP_SPIRAM);
    }

    if (!p->frame_buf || !p->scratch) {
        ESP_LOGE(TAG, "alloc failed: frame %u B, scratch %u B",
                 (unsigned)p->bank.frame_bytes, (unsigned)p->bank.max_enc);
        gif_player_close(p);
        return ESP_ERR_NO_MEM;
    }

    /* 先清成白色而不是留着 malloc 的垃圾：canvas 绑上之后 LVGL 可能在第一帧
       解出来之前就画一次。RGB565 全 1 = 白，和转换工具默认的底色一致。 */
    memset(p->frame_buf, 0xFF, p->bank.frame_bytes);
    return ESP_OK;
}

void gif_player_close(gif_player_t *p)
{
    if (!p) {
        return;
    }
    if (p->frame_buf) {
        heap_caps_free(p->frame_buf);
    }
    if (p->scratch) {
        heap_caps_free(p->scratch);
    }
    p->frame_buf = NULL;
    p->scratch = NULL;
    gif_bank_close(&p->bank);
    p->next_idx = 0;
    p->loops = 0;
}

static bool decode_zlib(gif_player_t *p, const uint8_t *enc, uint32_t len,
                        uint16_t idx)
{
    uLongf out_len = p->bank.frame_bytes;
    int rc = uncompress((Bytef *)p->frame_buf, &out_len,
                        (const Bytef *)enc, len);
    if (rc != Z_OK || out_len != p->bank.frame_bytes) {
        ESP_LOGE(TAG, "inflate frame %u: rc=%d out=%u", idx, rc,
                 (unsigned)out_len);
        return false;
    }
    return true;
}

/* JPEG 侧每帧都 open/close 一个 handle。handle 里存着上一帧的尺寸和霍夫曼表
   状态，复用需要先确认库支持「同尺寸换码流」；实测每帧 open/close 的开销在
   320² 的 17 ms 解码里看不出来，所以先走最保守的路径。 */
static bool decode_mjpeg(gif_player_t *p, const uint8_t *enc, uint32_t len,
                         uint16_t idx)
{
    /* esp_new_jpeg 会写它的输入缓冲（在里面改状态位），而 mmap 的 flash 是
       只读的，所以必须先拷到可写内存。这份拷贝是 JPEG 路径的固有成本。 */
    memcpy(p->scratch, enc, len);

    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
    cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;   /* 和面板、LVGL 一致，零转换 */
    jpeg_dec_handle_t h = NULL;
    if (jpeg_dec_open(&cfg, &h) != JPEG_ERR_OK) {
        ESP_LOGE(TAG, "jpeg_dec_open failed");
        return false;
    }

    jpeg_dec_io_t io = {
        .inbuf = p->scratch, .inbuf_len = (int)len,
        .outbuf = p->frame_buf, .out_size = (int)p->bank.frame_bytes,
    };
    jpeg_dec_header_info_t info = {0};
    jpeg_error_t err = jpeg_dec_parse_header(h, &io, &info);
    if (err != JPEG_ERR_OK) {
        ESP_LOGE(TAG, "jpeg frame %u: parse_header err=%d len=%u", idx,
                 (int)err, (unsigned)len);
        jpeg_dec_close(h);
        return false;
    }
    if (info.width != p->bank.width || info.height != p->bank.height) {
        ESP_LOGE(TAG, "jpeg frame %u: stream is %ux%u, header says %ux%u",
                 idx, info.width, info.height, p->bank.width, p->bank.height);
        jpeg_dec_close(h);
        return false;
    }
    err = jpeg_dec_process(h, &io);
    jpeg_dec_close(h);
    if (err != JPEG_ERR_OK) {
        ESP_LOGE(TAG, "jpeg frame %u: process err=%d", idx, (int)err);
        return false;
    }
    return true;
}

esp_err_t gif_player_decode_next(gif_player_t *p, uint16_t *delay_ms_out)
{
    if (!p || !p->frame_buf || !p->bank.frames) {
        return ESP_ERR_INVALID_STATE;
    }

    uint16_t idx = p->next_idx;
    uint32_t len = 0;
    const uint8_t *enc = gif_bank_frame(&p->bank, idx, &len);
    if (!enc || !len) {
        return ESP_FAIL;
    }

    int64_t t0 = esp_timer_get_time();
    bool ok = (p->bank.fmt == GIF_BANK_FMT_ZLIB565)
              ? decode_zlib(p, enc, len, idx)
              : decode_mjpeg(p, enc, len, idx);
    p->decode_us = (uint32_t)(esp_timer_get_time() - t0);
    if (!ok) {
        return ESP_FAIL;
    }

    if (delay_ms_out) {
        *delay_ms_out = gif_bank_delay_ms(&p->bank, idx);
    }

    /* 推进游标要在解码成功之后：失败时留在原帧，调用方重试就是重试同一帧，
       而不是静默跳过一帧。 */
    p->next_idx = (uint16_t)(idx + 1);
    if (p->next_idx >= p->bank.frames) {
        p->next_idx = 0;
        p->loops++;
    }
    return ESP_OK;
}

void gif_player_rewind(gif_player_t *p)
{
    if (!p) {
        return;
    }
    p->next_idx = 0;
    p->loops = 0;
}
