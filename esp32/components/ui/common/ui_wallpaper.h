/*
 * ui_wallpaper：将静态素材 bank 解码为 lv_image_dsc_t，并缓存相邻壁纸。
 * 缓存容量固定，目录容量决定可浏览张数；466² RGB565 每帧占 434,312 B。
 * 相邻切换前预取图源，避免同步解码阻塞切换动画。未命中时同步解码。
 * 缓存逐出会释放图源内存，调用方须保证显示中的图源仍在缓存内。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 同时留在 PSRAM 里的张数。3 = 上一张 + 当前 + 下一张，也就是「相邻滑动永不
   等解码」所需的最小值。每张 466² 常驻 424 KiB，所以这个数字直接是内存预算：
   4 张就 1.7 MB。要放宽先算 PSRAM。

   注意它**不是**能显示的壁纸张数上限 —— 那个上限是目录的 ASSET_STORE_MAX_SLOTS。 */
#define UI_WALLPAPER_CACHE  (3u)

/**
 * @brief 读一遍目录，返回能显示的壁纸张数。可重复调用（幂等）。
 *
 * 这一步**不解码**，所以很便宜（遍历 16 个 slot）。首页每次重建都会调它。
 * 真正的解码发生在第一次 ui_wallpaper_at()。
 *
 * @return storage 里静态图的张数。0 = 出厂空盘，调用方画纯色底、不做轮播。
 */
uint16_t ui_wallpaper_load(void);

/**
 * @brief 释放缓存里的所有壁纸，并忘掉张数。可重复调用。
 *
 * 退出首页时**不该**调它：那样每次从 GIF 页返回都要重解一次。它是给「素材变了」
 * 用的 —— 见 ui_wallpaper_invalidate()。
 */
void ui_wallpaper_unload(void);

/**
 * @brief 素材目录变了（蓝牙传进来一张、或者删掉一张），丢掉缓存并重读张数。
 *
 * 必须调：缓存是按「第 n 张图片」索引的，而删掉中间一张会让所有后面的编号往前
 * 挪一位 —— 不丢缓存的话，第 3 张的位置上显示的还是被删掉那张之后那张的旧内容。
 *
 * @return 重读之后的张数，语义同 ui_wallpaper_load()
 */
uint16_t ui_wallpaper_invalidate(void);

/** @brief 能显示的张数（来自目录，不是缓存里有几张）。 */
uint16_t ui_wallpaper_count(void);

/**
 * @brief 第 idx 张，可直接给 lv_image_set_src()。
 *
 * 缓存里有就直接返回；没有就**同步解码**（约 50 ms）并挤掉缓存里离 idx 最远的
 * 那一张。所以在动画路径上调它之前，应该已经用 ui_wallpaper_prefetch() 把它暖
 * 好了。
 *
 * 返回的指针在下一次 ui_wallpaper_at()/prefetch()（可能挤掉它）或 unload()/
 * invalidate() 之前有效。lv_image 绑了之后如果那张被挤掉，LVGL 会读到已释放的
 * 内存 —— 所以缓存至少 3 张：A/B 两个 image 对象最多同时绑 2 张，加上预取的
 * 第 3 张，挤掉的永远是没人绑着的那张。
 *
 * @return NULL = idx 越界，或这张 bank 解不出来（坏素材，调用方应跳过它）
 */
const lv_image_dsc_t *ui_wallpaper_at(uint16_t idx);

/**
 * @brief 把 idx 那张暖进缓存，已经在里面就什么都不做。
 *
 * 在平移动画**结束之后**调，用来把下一次可能要用的邻居准备好。会解码（约 50 ms
 * 阻塞 LVGL 任务），所以不要在动画进行中调。
 */
void ui_wallpaper_prefetch(uint16_t idx);

#ifdef __cplusplus
}
#endif
