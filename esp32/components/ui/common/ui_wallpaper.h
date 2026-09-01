/*
 * ui_wallpaper —— 把 storage 里的静态图 slot 解成能直接喂给 lv_image 的东西。
 *
 * 存在的理由是壁纸从「编进固件的 LV_IMAGE_DECLARE 数组」换成了「flash 里的
 * zlib bank」，而这两者对 LVGL 的样子必须一样：都是一个 lv_image_dsc_t。
 * 有了这层，ui_page_home.c 里那套 A/B 平移动画一行都不用改 —— 它换的仍然只是
 * lv_image_set_src() 的参数。
 *
 * ── 为什么是全解好常驻，而不是滑动时按需解 ──────────────────────────────────
 * 实测（466²，zlib RGB565，见 components/gif_player/README.md 的同类数字）：
 * 一张图 gif_player_open 14~17 ms、解码 34~38 ms。而壁纸切换是 250 ms 的平移
 * 动画，在动画中途插进 40 ms 的解码会看得见地卡一下。
 * 三张全解好是 3 x 424 KiB = 1.27 MB，实测空闲 PSRAM 5645 KiB、最大连续块
 * 5504 KiB，放得下且余量充足。所以选常驻：代价是可预测的内存，换来的是滑动
 * 路径上零解码。
 *
 * 张数上限存在的意义不是省内存，而是给「手机传了 20 张图进来」一个明确的行为：
 * 只取前 UI_WALLPAPER_MAX 张，而不是把 PSRAM 吃光然后在某次 alloc 失败的地方
 * 报一个和原因无关的错。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 3 张对应当前的三张 demo 壁纸。每张 466² 常驻 424 KiB，所以这个数字直接是
   内存预算：4 张就 1.7 MB。要放宽先算 PSRAM。 */
#define UI_WALLPAPER_MAX    (3u)

/**
 * @brief 解出 storage 里的静态图，最多 UI_WALLPAPER_MAX 张。
 *
 * **已经解好时直接返回张数，不重复解**。首页每次重建都会调它（进 GIF 页再回来
 * 就是一次重建），而重解三张要约 150 ms —— 那会变成每次返回首页都卡一下，
 * 且解出来的内容和已有的完全一样。
 *
 * 所以「刷新」是显式的：蓝牙传完新图之后先 ui_wallpaper_unload() 再 load()。
 *
 * @return 已解出来的张数。0 = 盘里没有静态图，或者一张都没解成功
 *         （两种情况调用方的处理相同：画纯色底，不做轮播）。
 */
uint16_t ui_wallpaper_load(void);

/** @brief 释放所有已解出的壁纸。可重复调用。 */
void ui_wallpaper_unload(void);

/** @brief 已解出的张数。0 表示没有壁纸可显示。 */
uint16_t ui_wallpaper_count(void);

/**
 * @brief 第 idx 张，可直接给 lv_image_set_src()。
 *
 * 返回的指针在 ui_wallpaper_unload() 之前一直有效且内容不变，所以 lv_image
 * 绑一次就不用再管。idx 越界返回 NULL。
 */
const lv_image_dsc_t *ui_wallpaper_at(uint16_t idx);

#ifdef __cplusplus
}
#endif
