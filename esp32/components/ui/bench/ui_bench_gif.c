/* 见 ui_bench_gif.h：三组场景各自要回答什么问题。 */
#include <string.h>

#include "esp_log.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include "lvgl.h"
#include "bsp_display.h"
#include "bsp_display_bench.h"

#include "ui_bench_gif.h"

static const char *TAG = "gif_bench";

/* 帧库在 storage 分区里的偏移。两个库顺序摆放，由 tools/flash_gif_banks.py 写入。
   偏移写死而不是做个目录：这是 bench，多一层目录格式就多一处会错的地方，而
   「哪个库在哪」由那个脚本和这里同时决定，改了要一起改。 */
#define GIF_BANK_SMALL_OFF  (0u)
#define GIF_BANK_FULL_OFF   (2u * 1024 * 1024)

#define GIF_MAGIC           (0x46474545u)   /* "EEGF" 小端 */
#define GIF_FRAME_ALIGN     (64u)

/* 每档跑多少帧。GIF 的帧数本身很少（14 / 10），所以要循环播放多轮才够统计。
   120 帧和其它场景保持一致，方便和抽屉那些数字直接比。 */
#define GIF_CAPTURE_FRAMES  (120)
#define GIF_WARMUP_FRAMES   (30)
#define GIF_ROUNDS          (3)

/* G0 纯读测试搬多少帧。取够大让 esp_timer 的分辨率不成为误差来源。 */
#define GIF_READ_ITERS      (40)

bool ui_bench_gif_bank_open(uint32_t offset, ui_bench_gif_bank_t *out)
{
    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "storage");
    if (!part) {
        ESP_LOGE(TAG, "no storage partition");
        return false;
    }

    /* 整个分区一次 mmap，而不是每个库 mmap 一次：S3 的 MMU 映射窗口是有限资源，
       而且这样两个库的相对偏移就是文件里的偏移，好对账。 */
    static const void *s_map;
    static esp_partition_mmap_handle_t s_handle;
    if (!s_map) {
        esp_err_t err = esp_partition_mmap(part, 0, part->size,
                                          ESP_PARTITION_MMAP_DATA, &s_map, &s_handle);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "mmap failed: %s", esp_err_to_name(err));
            return false;
        }
        ESP_LOGI(TAG, "storage mmap at %p size %u", s_map, (unsigned)part->size);
    }

    const uint8_t *p = (const uint8_t *)s_map + offset;
    uint32_t magic;
    memcpy(&magic, p, 4);
    if (magic != GIF_MAGIC) {
        ESP_LOGE(TAG, "bad magic at off %u: 0x%08x (bank not flashed?)",
                 (unsigned)offset, (unsigned)magic);
        return false;
    }

    uint16_t ver, fmt, frames, w, h, stride;
    memcpy(&ver,    p + 4,  2);
    memcpy(&fmt,    p + 6,  2);
    memcpy(&frames, p + 8,  2);
    memcpy(&w,      p + 10, 2);
    memcpy(&h,      p + 12, 2);
    memcpy(&stride, p + 14, 2);
    if (ver != 1 || fmt != 0 || !frames || !w || !h) {
        ESP_LOGE(TAG, "bad header v%u fmt%u %ux%u f%u", ver, fmt, w, h, frames);
        return false;
    }

    uint32_t hdr_len = 20u + 2u * frames;
    uint32_t pad = (GIF_FRAME_ALIGN - (hdr_len % GIF_FRAME_ALIGN)) % GIF_FRAME_ALIGN;

    out->base        = p;
    out->delays_ms   = (const uint16_t *)(p + 20);
    out->frame0      = p + hdr_len + pad;
    out->frames      = frames;
    out->width       = w;
    out->height      = h;
    out->stride      = stride;
    out->frame_bytes = (uint32_t)h * stride;

    ESP_LOGI(TAG, "bank@%u: %ux%u %u frames, %u B/frame, delay[0]=%u ms",
             (unsigned)offset, w, h, frames,
             (unsigned)out->frame_bytes, out->delays_ms[0]);
    return true;
}

static const uint8_t *bank_frame(const ui_bench_gif_bank_t *b, uint32_t idx)
{
    return b->frame0 + (uint32_t)(idx % b->frames) * b->frame_bytes;
}

/* ---- G0：flash 读的天花板 ----
 *
 * 不碰 LVGL、不碰面板，只把整帧从 mmap 的 flash 复制到目标内存，量 MB/s。
 * 目标分 SRAM 和 PSRAM 两档，因为 PSRAM 和 flash 共享同一条 MSPI 总线 ——
 * 「读 flash 写 PSRAM」有可能比「读 flash 写 SRAM」慢一大截，而搬运方案正好
 * 落在前者上。这一档先把这个数量级摸清楚。
 *
 * 每次换一帧读（idx 递增），不是反复读同一帧：同一帧会整个落在 cache 里，
 * 量出来的是 cache 带宽而不是 flash 带宽。
 */
static void gif_measure_read(const ui_bench_gif_bank_t *b, void *dst,
                             const char *label)
{
    /* 先跑一遍热身，把 MMU 页表和 cache 状态带到稳态。 */
    memcpy(dst, bank_frame(b, 0), b->frame_bytes);

    int64_t t0 = esp_timer_get_time();
    for (int i = 0; i < GIF_READ_ITERS; i++) {
        memcpy(dst, bank_frame(b, (uint32_t)i), b->frame_bytes);
    }
    int64_t dt = esp_timer_get_time() - t0;

    uint64_t total = (uint64_t)b->frame_bytes * GIF_READ_ITERS;
    double mbps = (double)total / (double)dt;           /* B/us == MB/s */
    double per_frame_us = (double)dt / GIF_READ_ITERS;

    printf("GIFREAD,target=%s,size=%ux%u,frame_bytes=%u,iters=%d,"
           "total_us=%lld,per_frame_us=%.0f,MBps=%.2f,max_fps=%.1f\n",
           label, b->width, b->height, (unsigned)b->frame_bytes,
           GIF_READ_ITERS, (long long)dt, per_frame_us,
           mbps, 1000000.0 / per_frame_us);
    fflush(stdout);
}

/* ---- G1/G2 共用的显示搭建 ----
 *
 * 用 lv_canvas 而不是 lv_image + lv_image_dsc_t：canvas 的 set_buffer 可以直接
 * 换指针，而 lv_image 换 src 会走一遍 decoder 的 open/close（缓存查找、可能的
 * 二次分配），那部分成本和「GIF 播放能不能跑起来」无关，会污染帧时。
 *
 * 白底：小图那一档屏幕上会有一圈露白，正好也验证了「小图只让中间脏」这件事 ——
 * 如果整屏都在刷，条带数就不会因为图小而减少。
 */
static lv_obj_t *s_canvas;
static lv_obj_t *s_scr;

static void gif_build_canvas(const ui_bench_gif_bank_t *b, void *initial_buf)
{
    s_scr = lv_screen_active();
    lv_obj_clean(s_scr);
    lv_obj_set_style_bg_color(s_scr, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(s_scr, LV_OPA_COVER, 0);

    s_canvas = lv_canvas_create(s_scr);
    /* RGB565 和帧库格式一致，所以 LVGL 拿到的是一份可以直接 blit 的缓冲，
       没有格式转换。这正是「预解码」想换来的东西。 */
    lv_canvas_set_buffer(s_canvas, initial_buf, b->width, b->height,
                         LV_COLOR_FORMAT_RGB565);
    lv_obj_center(s_canvas);
    lv_obj_remove_flag(s_canvas, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
}

/* 强制画一帧并等它真的刷完。和 ui_bench_scenarios.c 里的同名逻辑一致：
   不靠 LVGL 自己的定时器，否则量到的是「调度节奏」而不是「渲染多久」。 */
static void gif_force_frame(lv_display_t *disp)
{
    bsp_display_lock(0xFFFFFFFF);
    lv_obj_invalidate(s_canvas);
    lv_refr_now(disp);
    bsp_display_unlock();
}

/* ---- G1：LVGL 直接读 flash ----
 *
 * canvas 的缓冲指针每帧直接指到 mmap 出来的那一帧上，一次内存复制都没有。
 * 这是最简方案：没有搬运任务、没有双缓冲、没有 PSRAM 占用。
 * 如果这一档就达标，整个「队列 + 搬运任务」的设计就可以不做。
 */
static void gif_run_direct(lv_display_t *disp, const ui_bench_gif_bank_t *b,
                           const char *id)
{
    gif_build_canvas(b, (void *)bank_frame(b, 0));

    for (int round = 0; round < GIF_ROUNDS; round++) {
        char label[48];
        snprintf(label, sizeof(label), "%s_r%d", id, round);
        bsp_display_bench_start(label, GIF_WARMUP_FRAMES, GIF_CAPTURE_FRAMES);

        int total = GIF_WARMUP_FRAMES + GIF_CAPTURE_FRAMES;
        for (int f = 0; f < total; f++) {
            bsp_display_lock(0xFFFFFFFF);
            lv_canvas_set_buffer(s_canvas, (void *)bank_frame(b, (uint32_t)f),
                                 b->width, b->height, LV_COLOR_FORMAT_RGB565);
            bsp_display_unlock();
            gif_force_frame(disp);
        }
        bsp_display_bench_report();
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

/* ---- G2：搬运任务 + PSRAM 双缓冲 ----
 *
 * 结构就是提出的那个方案的最小可测版本：一个搬运任务把「下一帧」从 flash 预取到
 * PSRAM 的另一个缓冲，播放侧只用已经填好的那个。两个信号量做乒乓，不用队列 ——
 * 队列传的是缓冲所有权，双缓冲的所有权用两个二值信号量表达就够，少一层抽象。
 *
 * 关键是搬运任务钉在 **core 1**，LVGL 和播放在 core 0。这样「搬运」和「渲染」
 * 真的并行，才能看出搬运能不能被藏进渲染时间里。如果同核跑，量到的必然是两者
 * 相加，那就等于没测。
 */
typedef struct {
    const ui_bench_gif_bank_t *bank;
    uint8_t          *buf[2];
    SemaphoreHandle_t empty[2];   /* 缓冲可以被填了 */
    SemaphoreHandle_t full[2];    /* 缓冲已填好，可以画了 */
    volatile bool     stop;
    volatile uint32_t next_idx;
    /* 搬运任务累计等待时间：如果它几乎不等，说明搬运比渲染快、能被完全藏住；
       如果它一直在等，说明搬运是瓶颈。这个数字比「总时间」更能定位问题。 */
    volatile int64_t  copy_us_total;
    volatile uint32_t copies;
} gif_mover_t;

static gif_mover_t s_mover;

static void gif_mover_task(void *arg)
{
    gif_mover_t *m = (gif_mover_t *)arg;
    uint32_t slot = 0;
    while (!m->stop) {
        if (xSemaphoreTake(m->empty[slot], pdMS_TO_TICKS(200)) != pdTRUE) {
            continue;   /* 超时后重新检查 stop，否则收尾时会挂住 */
        }
        if (m->stop) {
            break;
        }
        int64_t t0 = esp_timer_get_time();
        memcpy(m->buf[slot], bank_frame(m->bank, m->next_idx), m->bank->frame_bytes);
        m->copy_us_total += esp_timer_get_time() - t0;
        m->copies++;
        m->next_idx++;
        xSemaphoreGive(m->full[slot]);
        slot ^= 1u;
    }
    vTaskDelete(NULL);
}

static void gif_run_mover(lv_display_t *disp, const ui_bench_gif_bank_t *b,
                          const char *id)
{
    gif_mover_t *m = &s_mover;
    memset(m, 0, sizeof(*m));
    m->bank = b;

    for (int i = 0; i < 2; i++) {
        /* PSRAM：SRAM 装不下 466² 两份（424 KiB x2 = 848 KiB，内部 RAM 总共
           才 ~400 KiB 可用）。而且方案本来就打算用 PSRAM 当帧缓冲池。 */
        m->buf[i] = heap_caps_malloc(b->frame_bytes, MALLOC_CAP_SPIRAM);
        m->empty[i] = xSemaphoreCreateBinary();
        m->full[i]  = xSemaphoreCreateBinary();
        if (!m->buf[i] || !m->empty[i] || !m->full[i]) {
            ESP_LOGE(TAG, "%s: alloc failed (%u B)", id, (unsigned)b->frame_bytes);
            goto cleanup;
        }
        xSemaphoreGive(m->empty[i]);   /* 两个槽一开始都空 */
    }

    gif_build_canvas(b, m->buf[0]);

    /* core 1，优先级高于 LVGL 任务但低于中断：它要在渲染的间隙里把活干完。 */
    if (xTaskCreatePinnedToCore(gif_mover_task, "gif_mover", 4096, m, 5, NULL, 1)
            != pdPASS) {
        ESP_LOGE(TAG, "%s: mover task create failed", id);
        goto cleanup;
    }

    for (int round = 0; round < GIF_ROUNDS; round++) {
        char label[48];
        snprintf(label, sizeof(label), "%s_r%d", id, round);
        m->copy_us_total = 0;
        m->copies = 0;
        bsp_display_bench_start(label, GIF_WARMUP_FRAMES, GIF_CAPTURE_FRAMES);

        int total = GIF_WARMUP_FRAMES + GIF_CAPTURE_FRAMES;
        uint32_t slot = 0;
        int64_t wait_us = 0;
        for (int f = 0; f < total; f++) {
            /* 等搬运任务把这个槽填好。这段等待就是「搬运追不上渲染」的直接证据。 */
            int64_t w0 = esp_timer_get_time();
            if (xSemaphoreTake(m->full[slot], pdMS_TO_TICKS(500)) != pdTRUE) {
                ESP_LOGW(TAG, "%s: mover starved at frame %d", label, f);
                continue;
            }
            wait_us += esp_timer_get_time() - w0;

            bsp_display_lock(0xFFFFFFFF);
            lv_canvas_set_buffer(s_canvas, m->buf[slot], b->width, b->height,
                                 LV_COLOR_FORMAT_RGB565);
            bsp_display_unlock();
            gif_force_frame(disp);

            xSemaphoreGive(m->empty[slot]);
            slot ^= 1u;
        }
        bsp_display_bench_report();
        /* 搬运侧的两个数字单独一行，和 BENCH 行分开：它们不是帧时的一部分，
           而是用来解释帧时的。 */
        printf("GIFMOVER,scenario=%s,copies=%u,copy_us_avg=%.0f,"
               "play_wait_us_avg=%.0f\n",
               label, (unsigned)m->copies,
               m->copies ? (double)m->copy_us_total / m->copies : 0.0,
               (double)wait_us / total);
        fflush(stdout);
        vTaskDelay(pdMS_TO_TICKS(50));
    }

cleanup:
    m->stop = true;
    /* 让搬运任务从 empty 上醒过来看到 stop。 */
    for (int i = 0; i < 2; i++) {
        if (m->empty[i]) {
            xSemaphoreGive(m->empty[i]);
        }
    }
    vTaskDelay(pdMS_TO_TICKS(300));
    for (int i = 0; i < 2; i++) {
        if (m->buf[i])   { heap_caps_free(m->buf[i]); m->buf[i] = NULL; }
        if (m->empty[i]) { vSemaphoreDelete(m->empty[i]); m->empty[i] = NULL; }
        if (m->full[i])  { vSemaphoreDelete(m->full[i]);  m->full[i] = NULL; }
    }
}

void ui_bench_gif_run(lv_display_t *disp)
{
    ui_bench_gif_bank_t small_bank, full_bank;
    bool has_small = ui_bench_gif_bank_open(GIF_BANK_SMALL_OFF, &small_bank);
    bool has_full  = ui_bench_gif_bank_open(GIF_BANK_FULL_OFF, &full_bank);

    if (!has_small && !has_full) {
        ESP_LOGE(TAG, "no bank found -- flash them first "
                      "(tools/flash_gif_banks.py)");
        return;
    }

    printf("\n==== GIF BENCH ====\n");
    printf("capture=%d rounds=%d\n", GIF_CAPTURE_FRAMES, GIF_ROUNDS);
    fflush(stdout);

    /* G0：先量纯读，两个目标各一次。这一档不画屏，所以放最前面 —— 后面的
       场景会把 cache 和 PSRAM 搞热，先量干净的。 */
    if (has_full) {
        void *sram = heap_caps_malloc(full_bank.frame_bytes, MALLOC_CAP_INTERNAL);
        if (sram) {
            gif_measure_read(&full_bank, sram, "SRAM");
            heap_caps_free(sram);
        } else {
            /* 466² 一帧 424 KiB，内部 RAM 大概率装不下 —— 那本身就是个结论：
               「不能用 SRAM 当整帧缓冲」。用小图那一档补测 SRAM 的带宽。 */
            ESP_LOGW(TAG, "466 frame does not fit internal RAM (%u B) -- "
                          "SRAM full-frame buffering is off the table",
                     (unsigned)full_bank.frame_bytes);
            if (has_small) {
                void *s2 = heap_caps_malloc(small_bank.frame_bytes, MALLOC_CAP_INTERNAL);
                if (s2) {
                    gif_measure_read(&small_bank, s2, "SRAM");
                    heap_caps_free(s2);
                }
            }
        }
        void *psram = heap_caps_malloc(full_bank.frame_bytes, MALLOC_CAP_SPIRAM);
        if (psram) {
            gif_measure_read(&full_bank, psram, "PSRAM");
            heap_caps_free(psram);
        }
    }

    /* G1：直接读 flash，两个尺寸。 */
    if (has_small) {
        gif_run_direct(disp, &small_bank, "G1_DIRECT_240");
    }
    if (has_full) {
        gif_run_direct(disp, &full_bank, "G1_DIRECT_466");
    }

    /* G2：搬运任务 + PSRAM 双缓冲，同样两个尺寸，和 G1 逐档做减法。 */
    if (has_small) {
        gif_run_mover(disp, &small_bank, "G2_MOVER_240");
    }
    if (has_full) {
        gif_run_mover(disp, &full_bank, "G2_MOVER_466");
    }

    printf("==== GIF BENCH DONE ====\n");
    fflush(stdout);
}

static void gif_task(void *arg)
{
    lv_display_t *disp = (lv_display_t *)arg;
    /* 等开机流程和第一帧安顿下来，和 ui_bench_scenarios 一致。 */
    vTaskDelay(pdMS_TO_TICKS(2000));
#if CONFIG_EEBADGE_GIF_DECODE_BENCH
    /* G3 用 version 2 的库，占着同样的分区槽位，所以和 G0/G1/G2 只能二选一。 */
    ui_bench_gif_decode_run(disp);
#else
    ui_bench_gif_run(disp);
#endif
    vTaskDelete(NULL);
}

void ui_bench_gif_start(lv_display_t *disp)
{
    /* 优先级 2、core 0：和 ui_bench_scenarios_start() 同样的位置，让它排在 LVGL
       任务之下，别把渲染时间抢走。栈 8 KB —— 这里不建控件树（只有一个 canvas），
       比场景那边的 12 KB 需求小。 */
    xTaskCreatePinnedToCore(gif_task, "gif_bench", 8192, disp, 2, NULL, 0);
}
