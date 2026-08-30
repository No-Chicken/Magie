/*
 * G3 —— 压缩格式的解码成本。
 *
 * 前面 G0/G1/G2 回答的是「刷得动吗」，答案是刷得动（466² 直读 flash 37.5 fps）。
 * 但也正是那一轮把瓶颈挪到了容量上：424 KiB/帧，7 MB 分区只装 0.65 秒。
 *
 * 离线量过的压缩率（tmp/jpeg_probe.py、tmp/bank_compress_probe.py）：
 *   MJPEG q85 4:4:4   17.5x   24.2 KiB/帧
 *   zlib(RGB565)       8.4x   50.6 KiB/帧
 * 两个都够用，所以选哪个不由压缩率决定，**由解码时间决定** —— 这是这一档要量的
 * 唯一一件事。25 fps 的预算是 40 ms/帧，而渲染已经花掉 26.7 ms（G1 实测），
 * 所以留给解码的只有 13 ms 左右。解码超过这个数，压缩方案就只能降帧率。
 *
 * 分两步量，不合在一起：
 *   G3a  纯解码。只解到一块 PSRAM 缓冲，不画屏。这是干净的解码时间。
 *   G3b  解码 + 渲染串起来跑，量真实帧时。和 G1 的 26.7 ms 做减法就知道解码
 *        能不能和渲染重叠（不能，因为在同一个任务里；这一档量的是串行总和）。
 */
#include <string.h>

#include "esp_log.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "lvgl.h"
#include "bsp_display.h"
#include "bsp_display_bench.h"
#include "esp_jpeg_dec.h"
#include "zlib.h"

#include "ui_bench_gif.h"

static const char *TAG = "gif_dec";

/* v2 库在 storage 分区里的偏移。接在 v1 的两个库后面（0 和 2M，各占到 6.14 MiB），
   所以这两个必须放在别处 —— 7 MB 分区已经快满了，量解码只需要几十帧，
   所以 v2 的库单独刷、不和 v1 共存。用同样的两个槽位。 */
#define DEC_BANK_SLOT0_OFF  (0u)
#define DEC_BANK_SLOT1_OFF  (2u * 1024 * 1024)

#define DEC_MAGIC       (0x46474545u)
#define DEC_ALIGN       (64u)
#define DEC_FMT_MJPEG   (1u)
#define DEC_FMT_ZLIB    (2u)

#define DEC_ITERS       (40)    /* 纯解码轮数 */
#define DEC_CAPTURE     (120)
#define DEC_WARMUP      (30)
#define DEC_ROUNDS      (3)

typedef struct {
    const uint8_t  *payload;
    const uint16_t *delays_ms;
    const uint32_t *offsets;
    const uint32_t *lengths;
    uint16_t        fmt, frames, width, height, stride;
    uint32_t        max_enc;
    uint32_t        frame_bytes;   /* 解码后的大小 */
} dec_bank_t;

static bool dec_bank_open(const void *map, uint32_t offset, dec_bank_t *out)
{
    const uint8_t *p = (const uint8_t *)map + offset;
    uint32_t magic;
    memcpy(&magic, p, 4);
    if (magic != DEC_MAGIC) {
        ESP_LOGE(TAG, "bad magic at +%u: 0x%08x", (unsigned)offset, (unsigned)magic);
        return false;
    }
    uint16_t ver, fmt, frames, w, h, stride;
    uint32_t max_enc;
    memcpy(&ver, p + 4, 2);      memcpy(&fmt, p + 6, 2);
    memcpy(&frames, p + 8, 2);   memcpy(&w, p + 10, 2);
    memcpy(&h, p + 12, 2);       memcpy(&stride, p + 14, 2);
    memcpy(&max_enc, p + 16, 4);
    if (ver != 2 || !frames || !w || !h ||
        (fmt != DEC_FMT_MJPEG && fmt != DEC_FMT_ZLIB)) {
        ESP_LOGE(TAG, "bad v2 header v%u fmt%u %ux%u f%u", ver, fmt, w, h, frames);
        return false;
    }

    uint32_t hdr_len = 20u + 2u * frames + 4u * frames + 4u * frames;
    uint32_t pad = (DEC_ALIGN - (hdr_len % DEC_ALIGN)) % DEC_ALIGN;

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

    ESP_LOGI(TAG, "v2 bank@%u: fmt%u %ux%u %u frames, enc max %u B, dec %u B",
             (unsigned)offset, fmt, w, h, frames,
             (unsigned)max_enc, (unsigned)out->frame_bytes);
    return true;
}

/* ---- 单帧解码 ----
 *
 * JPEG 侧每帧都 open/close 一个 handle。这不是偷懒：esp_new_jpeg 的 handle 里
 * 存着上一帧的尺寸和霍夫曼表状态，复用需要先确认它支持「同尺寸换码流」，而那本身
 * 就是要验的东西。先量最保守的路径，如果差 handle 复用那点时间才有必要，再去验。
 */
static bool dec_one(const dec_bank_t *b, uint32_t idx, uint8_t *dst, uint8_t *scratch)
{
    uint32_t i = idx % b->frames;
    const uint8_t *enc = b->payload + b->offsets[i];
    uint32_t len = b->lengths[i];

    if (b->fmt == DEC_FMT_ZLIB) {
        uLongf out_len = b->frame_bytes;
        int rc = uncompress((Bytef *)dst, &out_len, (const Bytef *)enc, len);
        if (rc != Z_OK || out_len != b->frame_bytes) {
            ESP_LOGE(TAG, "inflate frame %u: rc=%d out=%u", (unsigned)i, rc,
                     (unsigned)out_len);
            return false;
        }
        return true;
    }

    /* esp_new_jpeg 要求输入缓冲可写（它在里面改状态位），而 mmap 的 flash 是只读，
       所以先 memcpy 到 scratch。这份复制是 JPEG 路径的固有成本，必须算进去。 */
    memcpy(scratch, enc, len);

    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
    cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;   /* 和面板、和 LVGL 一致，零转换 */
    jpeg_dec_handle_t h = NULL;
    if (jpeg_dec_open(&cfg, &h) != JPEG_ERR_OK) {
        ESP_LOGE(TAG, "jpeg_dec_open failed");
        return false;
    }
    jpeg_dec_io_t io = {
        .inbuf = scratch, .inbuf_len = (int)len,
        .outbuf = dst, .out_size = (int)b->frame_bytes,
    };
    jpeg_dec_header_info_t info = {0};
    jpeg_error_t err = jpeg_dec_parse_header(h, &io, &info);
    if (err != JPEG_ERR_OK) {
        ESP_LOGE(TAG, "jpeg frame %u: parse_header err=%d (len=%u, "
                      "sof=%02x%02x)", (unsigned)i, (int)err, (unsigned)len,
                 scratch[0], scratch[1]);
        jpeg_dec_close(h);
        return false;
    }
    if (info.width != b->width || info.height != b->height) {
        ESP_LOGE(TAG, "jpeg frame %u: header says %ux%u, bank says %ux%u",
                 (unsigned)i, info.width, info.height, b->width, b->height);
        jpeg_dec_close(h);
        return false;
    }
    err = jpeg_dec_process(h, &io);
    jpeg_dec_close(h);
    if (err != JPEG_ERR_OK) {
        ESP_LOGE(TAG, "jpeg frame %u: process err=%d", (unsigned)i, (int)err);
        return false;
    }
    return true;
}

/* ---- G3a：纯解码时间 ---- */
static void dec_measure(const dec_bank_t *b, uint8_t *dst, uint8_t *scratch,
                        const char *label)
{
    if (!dec_one(b, 0, dst, scratch)) {   /* 热身，也顺便验证格式对 */
        return;
    }
    int64_t worst = 0;
    int64_t t0 = esp_timer_get_time();
    for (int i = 0; i < DEC_ITERS; i++) {
        int64_t f0 = esp_timer_get_time();
        if (!dec_one(b, (uint32_t)i, dst, scratch)) {
            return;
        }
        int64_t d = esp_timer_get_time() - f0;
        if (d > worst) worst = d;
    }
    int64_t dt = esp_timer_get_time() - t0;
    double avg = (double)dt / DEC_ITERS;

    printf("GIFDEC,fmt=%s,label=%s,size=%ux%u,iters=%d,dec_avg_us=%.0f,"
           "dec_max_us=%lld,max_fps=%.1f,budget_left_us=%.0f\n",
           b->fmt == DEC_FMT_MJPEG ? "mjpeg" : "zlib", label,
           b->width, b->height, DEC_ITERS, avg, (long long)worst,
           1000000.0 / avg, 40000.0 - avg);
    fflush(stdout);
}

/* ---- G3b：解码 + 渲染，端到端 ---- */
static lv_obj_t *s_dec_canvas;

static void dec_run_play(lv_display_t *disp, const dec_bank_t *b,
                         uint8_t *dst, uint8_t *scratch, const char *id)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_clean(scr);
    lv_obj_set_style_bg_color(scr, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    s_dec_canvas = lv_canvas_create(scr);
    lv_canvas_set_buffer(s_dec_canvas, dst, b->width, b->height,
                         LV_COLOR_FORMAT_RGB565);
    lv_obj_center(s_dec_canvas);
    lv_obj_remove_flag(s_dec_canvas, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    for (int round = 0; round < DEC_ROUNDS; round++) {
        char label[48];
        snprintf(label, sizeof(label), "%s_r%d", id, round);
        int64_t dec_us = 0;
        bsp_display_bench_start(label, DEC_WARMUP, DEC_CAPTURE);

        int total = DEC_WARMUP + DEC_CAPTURE;
        for (int f = 0; f < total; f++) {
            /* 解码直接写进 canvas 正在用的那块缓冲。会不会撕裂？会 —— 但这一档
               量的是时间上限，撕裂问题留给设计阶段（双缓冲能解决，成本已经在
               G2 量过了）。 */
            int64_t d0 = esp_timer_get_time();
            if (!dec_one(b, (uint32_t)f, dst, scratch)) {
                return;
            }
            dec_us += esp_timer_get_time() - d0;

            bsp_display_lock(0xFFFFFFFF);
            lv_obj_invalidate(s_dec_canvas);
            lv_refr_now(disp);
            bsp_display_unlock();
        }
        bsp_display_bench_report();
        printf("GIFDECPLAY,scenario=%s,dec_us_avg=%.0f\n",
               label, (double)dec_us / total);
        fflush(stdout);
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

/* ---- G3c：按 GIF 原始速率播放 ----
 *
 * G3a/G3b 都是「尽可能快」地跑，量的是上限。但那不是用户会看到的东西 —— cat1
 * 的 40 ms 延时意味着它本该 25 fps 播 3.3 秒，而全速跑完 80 帧只要 1.6 秒，
 * 所以看起来是「一闪就播完了」。
 *
 * 这一档按 delays_ms 定时，量的是两件事：
 *   实际达成的帧间隔 vs 素材要求的间隔 —— 差值就是「跟不上」的量化值
 *   有多少帧是迟到的（解码+渲染超过了那一帧的预算）
 *
 * 定时基准用「上一帧的目标时刻 + 这一帧的 delay」而不是「现在 + delay」：
 * 后者会把每帧的处理时间累积成漂移，播 10 秒就慢出好几帧。
 */
static void dec_run_paced(lv_display_t *disp, const dec_bank_t *b,
                          uint8_t *dst, uint8_t *scratch, const char *id)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_clean(scr);
    lv_obj_set_style_bg_color(scr, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_t *canvas = lv_canvas_create(scr);
    lv_canvas_set_buffer(canvas, dst, b->width, b->height, LV_COLOR_FORMAT_RGB565);
    lv_obj_center(canvas);
    lv_obj_remove_flag(canvas, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    uint32_t want_total_ms = 0;
    for (uint32_t i = 0; i < b->frames; i++) {
        want_total_ms += b->delays_ms[i];
    }

    int64_t t_start = esp_timer_get_time();
    int64_t target = t_start;
    uint32_t late = 0;
    int64_t late_us_total = 0;

    /* 完整播两轮，这样「循环接缝处」也在测量里。 */
    uint32_t total_frames = b->frames * 2u;
    for (uint32_t f = 0; f < total_frames; f++) {
        uint32_t i = f % b->frames;
        target += (int64_t)b->delays_ms[i] * 1000;

        if (!dec_one(b, i, dst, scratch)) {
            return;
        }
        bsp_display_lock(0xFFFFFFFF);
        lv_obj_invalidate(canvas);
        lv_refr_now(disp);
        bsp_display_unlock();

        int64_t now = esp_timer_get_time();
        if (now > target) {
            late++;
            late_us_total += now - target;
        } else {
            /* vTaskDelay 的粒度是一个 tick（默认 10 ms），比 40 ms 的帧间隔粗，
               所以只用它睡到「还差不到一个 tick」，剩下的忙等。忙等在 bench 里
               可以接受，产品里应该换成定时器回调。 */
            int64_t sleep_us = target - now;
            if (sleep_us > 10000) {
                vTaskDelay(pdMS_TO_TICKS((sleep_us - 5000) / 1000));
            }
            while (esp_timer_get_time() < target) {
                /* spin */
            }
        }
    }

    int64_t elapsed_ms = (esp_timer_get_time() - t_start) / 1000;
    uint32_t want_ms = want_total_ms * 2u;
    printf("GIFPACED,scenario=%s,size=%ux%u,frames=%u,want_ms=%u,got_ms=%lld,"
           "late_frames=%u,late_pct=%.1f,late_us_avg=%.0f,speed=%.3f\n",
           id, b->width, b->height, (unsigned)total_frames, (unsigned)want_ms,
           (long long)elapsed_ms, (unsigned)late,
           100.0 * late / total_frames,
           late ? (double)late_us_total / late : 0.0,
           want_ms ? (double)want_ms / (double)elapsed_ms : 0.0);
    fflush(stdout);
}

void ui_bench_gif_decode_run(lv_display_t *disp)
{
    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "storage");
    if (!part) {
        ESP_LOGE(TAG, "no storage partition");
        return;
    }
    const void *map = NULL;
    esp_partition_mmap_handle_t handle;
    if (esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA,
                           &map, &handle) != ESP_OK) {
        ESP_LOGE(TAG, "mmap failed");
        return;
    }

    dec_bank_t mj, zl;
    bool has_mj = dec_bank_open(map, DEC_BANK_SLOT0_OFF, &mj);
    bool has_zl = dec_bank_open(map, DEC_BANK_SLOT1_OFF, &zl);
    if (!has_mj && !has_zl) {
        ESP_LOGE(TAG, "no v2 bank -- flash them "
                      "(tools/gif_to_bank_compressed.py + flash_gif_banks.py)");
        return;
    }

    /* 一块解码目标 + 一块编码 scratch，两个格式共用，按最大的分配。
       解码目标必须 PSRAM（434 KiB 装不进内部 RAM，G0 已经证实）；scratch 只有
       几十 KB，放内部 RAM —— JPEG 解码器会反复随机访问它，PSRAM 的延迟会
       直接算进解码时间里。 */
    uint32_t dec_sz = 0, enc_sz = 0;
    if (has_mj) { dec_sz = mj.frame_bytes; enc_sz = mj.max_enc; }
    if (has_zl) {
        if (zl.frame_bytes > dec_sz) dec_sz = zl.frame_bytes;
        if (zl.max_enc > enc_sz)     enc_sz = zl.max_enc;
    }
    uint8_t *dst = heap_caps_aligned_alloc(16, dec_sz, MALLOC_CAP_SPIRAM);
    /* 16 B 对齐是 esp_jpeg_dec.h 对 outbuf 的硬要求（"The buffer must be
       aligned 16 byte"）。heap_caps_malloc 通常已经够齐，但「通常」不是保证，
       而不齐的表现是 INVALID_PARAM —— 那个错误码有好几种成因，不值得靠猜排除。 */
    uint8_t *scratch = heap_caps_aligned_alloc(16, enc_sz, MALLOC_CAP_INTERNAL);
    if (!scratch) {
        ESP_LOGW(TAG, "scratch %u B not in internal RAM, falling back to PSRAM "
                      "(this will inflate the JPEG numbers)", (unsigned)enc_sz);
        scratch = heap_caps_aligned_alloc(16, enc_sz, MALLOC_CAP_SPIRAM);
    }
    if (!dst || !scratch) {
        ESP_LOGE(TAG, "alloc failed dec=%u enc=%u", (unsigned)dec_sz, (unsigned)enc_sz);
        return;
    }

    printf("\n==== GIF DECODE BENCH ====\n");
    fflush(stdout);

    if (has_mj) dec_measure(&mj, dst, scratch, "G3A_SLOT0");
    if (has_zl) dec_measure(&zl, dst, scratch, "G3A_SLOT1");
    if (has_mj) dec_run_play(disp, &mj, dst, scratch, "G3B_SLOT0_466");
    if (has_zl) dec_run_play(disp, &zl, dst, scratch, "G3B_SLOT1_466");
    /* 最后跑按原速那一档：它是唯一「看起来像成品」的，跑完停在这里方便肉眼看。 */
    if (has_mj) dec_run_paced(disp, &mj, dst, scratch, "G3C_PACED_SLOT0");
    if (has_zl) dec_run_paced(disp, &zl, dst, scratch, "G3C_PACED_SLOT1");

    printf("==== GIF DECODE BENCH DONE ====\n");
    fflush(stdout);
    heap_caps_free(dst);
    heap_caps_free(scratch);
}
