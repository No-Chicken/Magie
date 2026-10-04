/*
 * lv_lib_anim —— 围绕 lv_anim 的一层薄封装，装的是 UI 里常用的那几种过渡。
 */
#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 在 `ms` 毫秒内把一个对象的不透明度从 0 淡入到全不透明。 */
void lv_lib_anim_fade_in(lv_obj_t *obj, uint32_t ms);

/** 从当前透明度过渡到 opa；替换本库已有透明度动画，不影响位移动画。
 * 完成回调可通过 lv_anim_get_user_data() 取上下文；取消不触发完成回调。
 * 返回 false 表示对象为空或动画分配失败，由调用方决定降级方式。
 */
bool lv_lib_anim_fade_to(lv_obj_t *obj, lv_opa_t opa, uint32_t ms,
                         lv_anim_completed_cb_t done_cb, void *user_data);

/** 只取消本库的透明度动画，保留当前透明度，不修改控件内容。 */
void lv_lib_anim_fade_cancel(lv_obj_t *obj);

typedef enum {
    LV_LIB_ANIM_DIR_LEFT,
    LV_LIB_ANIM_DIR_RIGHT,
    LV_LIB_ANIM_DIR_TOP,
    LV_LIB_ANIM_DIR_BOTTOM,
} lv_lib_anim_dir_t;

/** 把一个对象从指定的屏幕边缘滑进来，停到它对齐后的位置。 */
void lv_lib_anim_slide_in(lv_obj_t *obj, lv_lib_anim_dir_t dir, uint32_t ms);

/** 开机时给 `obj` 做淡入；结束时调用 `done_cb`（可为 NULL）。 */
void lv_lib_anim_startup(lv_obj_t *obj, void (*done_cb)(void));

/** startup 淡入，同步回调 0..100 进度；取消时不调用完成回调。
 * 分配失败遵循 LVGL 的 malloc 断言配置；框架返回 NULL 时返回 false。
 */
bool lv_lib_anim_startup_with_progress(lv_obj_t *obj, void (*done_cb)(void),
                                      void (*progress_cb)(int));
void lv_lib_anim_startup_cancel(lv_obj_t *obj);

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
