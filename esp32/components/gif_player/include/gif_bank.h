/*
 * gif_bank —— 「一段预编码好的动画」在 flash 里的存放格式。
 *
 * 只做两件事：校验一个 bank 头，以及按帧序号取出那一帧的编码字节和它该显示
 * 多久。它不解码、不认识 JPEG、不碰 LVGL，所以将来写蓝牙接收的那一侧可以只
 * 依赖这一个头文件来生成/校验 bank，不必把解码器和 UI 一起拖进去。
 *
 * 格式（version 2，由 tools/gif_to_bank_compressed.py 产生）：
 *
 *     offset  0   magic    "EEGF"
 *             4   version  u16 = 2
 *             6   format   u16   1 = MJPEG, 2 = zlib(RGB565LE)
 *             8   frames   u16
 *            10   width    u16
 *            12   height   u16
 *            14   stride   u16   解码后每行字节数（= width * 2）
 *            16   max_enc  u32   最大的一帧编码字节数
 *            20   delays   u16 * frames   毫秒
 *                offsets  u32 * frames   相对 payload 起点
 *                lengths  u32 * frames   编码字节数
 *                (补齐到 64)
 *                编码帧 0, 1, ... 各自补齐到 64
 *
 * 帧长可变，所以必须有 offsets 表 —— 定长格式靠乘法定位，表达不了这个。
 * max_enc 存在的意义是播放侧可以一次性分配好 scratch，播放中永不 malloc。
 *
 * 「分区里没有 bank」是正常状态，不是错误：出厂设备就是这样，手机还没传过
 * 东西。gif_bank_open() 对此返回 ESP_ERR_NOT_FOUND，调用方应当画个占位而不是
 * 当成故障。
 */
#pragma once

#include <stdint.h>
#include "esp_err.h"
#include "esp_partition.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GIF_BANK_MAGIC        (0x46474545u)   /* "EEGF" 小端 */
#define GIF_BANK_VERSION      (2u)
#define GIF_BANK_ALIGN        (64u)

typedef enum {
    GIF_BANK_FMT_MJPEG = 1,
    GIF_BANK_FMT_ZLIB565 = 2,
} gif_bank_fmt_t;

typedef struct {
    /* mmap 句柄归 bank 所有，gif_bank_close() 释放。payload/表指针全部指进
       mmap 出来的那段只读地址空间，所以它们的寿命 = bank 的寿命。 */
    esp_partition_mmap_handle_t mmap_handle;
    const void     *mmap_base;

    const uint8_t  *payload;
    const uint16_t *delays_ms;
    const uint32_t *offsets;
    const uint32_t *lengths;

    uint16_t        fmt;
    uint16_t        frames;
    uint16_t        width;
    uint16_t        height;
    uint16_t        stride;
    uint32_t        max_enc;      /*!< 最大编码帧字节数，用来定 scratch 大小 */
    uint32_t        frame_bytes;  /*!< 解码后一帧的字节数 = height * stride */
} gif_bank_t;

/**
 * @brief 打开 storage 分区里 offset 处的 bank。
 *
 * 成功后 out 里的所有指针有效直到 gif_bank_close()。
 *
 * @param offset  分区内偏移，当前布局只用 0
 * @return ESP_OK；ESP_ERR_NOT_FOUND = magic 不对（含「还没传过 GIF」的正常
 *         情况）；ESP_ERR_INVALID_VERSION = 版本或字段不合法；
 *         ESP_ERR_NOT_SUPPORTED = 未知 format；其它为 mmap 的错误码
 */
esp_err_t gif_bank_open(uint32_t offset, gif_bank_t *out);

/** @brief 释放 mmap。close 之后 bank 里的指针全部失效。 */
void gif_bank_close(gif_bank_t *bank);

/**
 * @brief 取第 idx 帧的编码数据。idx 越界返回 NULL。
 *
 * 返回的指针指向 mmap 的 flash，**只读**。需要可写输入的解码器（esp_new_jpeg
 * 就是）必须先自己拷一份出来。
 */
const uint8_t *gif_bank_frame(const gif_bank_t *bank, uint16_t idx,
                              uint32_t *len_out);

/** @brief 第 idx 帧该显示多久（毫秒）。idx 越界返回 0。 */
uint16_t gif_bank_delay_ms(const gif_bank_t *bank, uint16_t idx);

/** @brief 播完一整轮需要的毫秒数。用来判断实际播放有没有跟上。 */
uint32_t gif_bank_loop_ms(const gif_bank_t *bank);

#ifdef __cplusplus
}
#endif
