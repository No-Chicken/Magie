/*
 * gif_player —— 把 bank 里的一帧解码到一块 RGB565 缓冲。
 *
 * 刻意不碰 LVGL、不起任务、也不装定时器：它是个纯状态机，「什么时候解下一帧」
 * 由调用方决定。这样时序策略（按 delay 定时、纠偏、丢帧）留在前端，播放层可以
 * 被 LVGL 页驱动，也能被一段不带 UI 的测试代码驱动。
 *
 * 典型用法：
 *
 *     gif_player_t p;
 *     if (!slot || gif_player_open(&p, slot->offset) != ESP_OK) { 画占位; return; }
 *     canvas 绑 gif_player_frame_buf(&p)，尺寸用 gif_player_width/height()
 *     每到点：gif_player_decode_next(&p, &delay) -> invalidate(canvas)
 *     canvas 不再使用帧缓冲后调用 gif_player_close(&p);
 *
 * 缓冲的所有权在 player 手上，close 之前一直有效，中途不会重新分配 ——
 * canvas 绑一次就不用再管。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "gif_bank.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    gif_bank_t bank;
    uint8_t   *frame_buf;    /*!< PSRAM，RGB565，frame_bytes 大小 */
    uint8_t   *scratch;      /*!< 内部 RAM 优先，max_enc 大小 */
    uint16_t   next_idx;     /*!< 下一次 decode_next 要解的帧 */
    uint32_t   loops;        /*!< 已播完的整轮数 */
    uint32_t   decode_us;    /*!< 上一帧的纯解码耗时，给统计用 */
} gif_player_t;

/**
 * @brief 打开 bank 并按它的头分配缓冲。
 *
 * @param offset  素材目录项的 offset，相对于 storage 分区起点
 * @return ESP_OK；ESP_ERR_NO_MEM = 缓冲分配失败；其余见 gif_bank_open()
 */
esp_err_t gif_player_open(gif_player_t *p, uint32_t offset);

/** @brief 释放缓冲和 mmap。可重复调用。 */
void gif_player_close(gif_player_t *p);

/**
 * @brief 解下一帧到内部缓冲。
 *
 * @param delay_ms_out  可为 NULL；否则填入**这一帧**该显示多久
 * @return ESP_OK / ESP_FAIL（解码失败，缓冲内容未定义）
 */
esp_err_t gif_player_decode_next(gif_player_t *p, uint16_t *delay_ms_out);

/** @brief 回到第 0 帧，轮数计数清零。 */
void gif_player_rewind(gif_player_t *p);

/** @brief 帧缓冲首地址；未打开时为 NULL。canvas 绑这个。 */
static inline uint8_t *gif_player_frame_buf(const gif_player_t *p)
{
    return p ? p->frame_buf : NULL;
}

static inline uint16_t gif_player_width(const gif_player_t *p)
{
    return p ? p->bank.width : 0;
}

static inline uint16_t gif_player_height(const gif_player_t *p)
{
    return p ? p->bank.height : 0;
}

static inline uint16_t gif_player_frame_count(const gif_player_t *p)
{
    return p ? p->bank.frames : 0;
}

/** @brief 播完一整轮需要多少毫秒。前端拿它和实测耗时比，判断有没有跟上。 */
static inline uint32_t gif_player_loop_ms(const gif_player_t *p)
{
    return p ? gif_bank_loop_ms(&p->bank) : 0;
}

/** @brief 已播完的整轮数。前端靠它判断「一轮播完了」来打统计。 */
static inline uint32_t gif_player_loops(const gif_player_t *p)
{
    return p ? p->loops : 0;
}

/** @brief 上一帧的纯解码耗时（微秒）。 */
static inline uint32_t gif_player_last_decode_us(const gif_player_t *p)
{
    return p ? p->decode_us : 0;
}

#ifdef __cplusplus
}
#endif
