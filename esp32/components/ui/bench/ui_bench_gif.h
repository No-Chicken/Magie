/*
 * ui_bench_gif —— GIF 播放方案的硬件可行性测量。
 *
 * 要回答的是三个独立的问题，所以分三组场景，不是一个「播放器 demo」：
 *
 *   G0  flash 读的天花板。不经过 LVGL、不画屏，纯粹把一帧从 mmap 的 flash
 *       搬到内存里，得出 MB/s。466² RGB565 一帧 424 KiB，要跑 25 fps 就需要
 *       10.6 MB/s 持续读 —— 这一步先确认 flash 侧够不够，不够的话后面全白测。
 *
 *   G1  端到端帧时，LVGL 直接拿 mmap 的 flash 指针当图像源，没有任何 RAM 中转。
 *       两个尺寸各一档：240² 居中（只碰约 8 条条带）和 466² 全屏（15 条全碰）。
 *       这一组量的是「最简方案能不能达标」。
 *
 *   G2  同样两个尺寸，但中间加一个搬运任务：把帧从 flash 预取到 PSRAM 双缓冲，
 *       LVGL 读 PSRAM。这一组回答「队列式装缓存」到底值不值 —— flash 走 MMU +
 *       cache，PSRAM 走同一条 MSPI 总线，所以搬运有可能反而更慢。**这是要测的
 *       假设，不是已知结论。**
 *
 * 素材放在 storage 分区（partitions_16mb.csv 里那个 7M 的 spiffs 分区），用
 * esp_partition_mmap 拿指针。刻意不进 app 二进制：466² 十帧就是 4.14 MiB，
 * 编到固件里每次改代码都要重刷一遍。
 *
 * 帧的格式由 tools/gif_to_frames.py 生成，头部结构见那个脚本的 docstring。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 一个已 mmap 的帧库。 */
typedef struct {
    const uint8_t  *base;       /* mmap 起始地址 */
    const uint8_t  *frame0;     /* 第一帧的像素起始 */
    const uint16_t *delays_ms;  /* frames 个元素 */
    uint16_t        frames;
    uint16_t        width;
    uint16_t        height;
    uint16_t        stride;
    uint32_t        frame_bytes;
} ui_bench_gif_bank_t;

/**
 * @brief 把 storage 分区里指定偏移处的帧库 mmap 出来并校验头部。
 *
 * @param offset  分区内偏移（多个帧库顺序放在同一个分区里）
 * @param out     成功时填好
 * @return true 表示 magic/版本/尺寸都对
 */
bool ui_bench_gif_bank_open(uint32_t offset, ui_bench_gif_bank_t *out);

/** 跑完整套 GIF 场景。由 ui_bench_gif_start() 的任务调，也可以直接调。 */
void ui_bench_gif_run(lv_display_t *disp);

/**
 * @brief 起一个任务跑 GIF 场景。
 *
 * 和 ui_bench_scenarios_start() 一样要单独一个任务：场景里有 vTaskDelay 和
 * 信号量等待，不能占着 app_main 的栈跑。
 */
void ui_bench_gif_start(lv_display_t *disp);

/**
 * @brief G3：压缩帧库的解码成本（MJPEG vs zlib）。
 *
 * 在 ui_bench_gif_decode.c 里。和上面那套是**不同的库格式**（version 2，
 * 变长帧 + 偏移表），所以不能和 G0/G1/G2 同时刷 —— 两者用同样的分区槽位。
 * 由 CONFIG_EEBADGE_GIF_DECODE_BENCH 决定跑哪一套。
 */
void ui_bench_gif_decode_run(lv_display_t *disp);

#ifdef __cplusplus
}
#endif
