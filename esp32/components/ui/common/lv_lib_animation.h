/*
 * lv_lib_anim — small wrappers around lv_anim for common UI transitions.
 */
#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Fade an object's opacity from 0 to full over `ms`. */
void lv_lib_anim_fade_in(lv_obj_t *obj, uint32_t ms);

typedef enum {
    LV_LIB_ANIM_DIR_LEFT,
    LV_LIB_ANIM_DIR_RIGHT,
    LV_LIB_ANIM_DIR_TOP,
    LV_LIB_ANIM_DIR_BOTTOM,
} lv_lib_anim_dir_t;

/** Slide an object in from the given screen edge to its aligned position. */
void lv_lib_anim_slide_in(lv_obj_t *obj, lv_lib_anim_dir_t dir, uint32_t ms);

/** Startup fade-in on `obj`; `done_cb` (may be NULL) fires when finished. */
void lv_lib_anim_startup(lv_obj_t *obj, void (*done_cb)(void));

/**
 * @brief 轮播式横向换页：`out` 滑出屏幕，`in` 从对侧滑入到 x = 0。
 *
 * 两个对象同时动，用同一条缓动曲线，所以看起来是一整块在平移。调用前
 * 把 `in` 的内容设好即可，它的起始 x 由本函数摆放，不必自己先 set_x。
 *
 * `done_cb` 只挂在 `in` 上（两个都挂会让回调跑两遍），滑完时触发，可传 NULL。
 * 回调里通常要交换"当前/备用"两个指针。
 *
 * @param out       当前显示、要被滑走的对象
 * @param in        新内容、要滑进来的对象
 * @param distance  位移量，正数表示 `in` 从右侧进来（手指往左划看下一张），
 *                  负数表示从左侧进来。一般传 ±屏宽。
 * @param ms        动画时长
 * @param done_cb   结束回调，可为 NULL
 */
void lv_lib_anim_slide_swap(lv_obj_t *out, lv_obj_t *in, int32_t distance,
                            uint32_t ms, lv_anim_completed_cb_t done_cb);

#ifdef __cplusplus
}
#endif
