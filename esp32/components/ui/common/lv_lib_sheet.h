/*
 * lv_lib_sheet —— 从屏幕顶部下拉的抽屉面板（跟手拖动 + 松手吸附）。
 *
 * 只管「怎么动」，完全不知道抽屉里装了什么：内容由调用方往
 * lv_lib_sheet_get_content() 返回的容器里自己塞。想知道该不该开背景模糊之类
 * 的，注册 state_cb 听状态变化，抽屉本身不认识模糊这个概念。
 *
 * 实现上它是一个铺满 parent 的纵向滚动视口，开合就是滚动位置，跟手和松手
 * 吸附全部交给 LVGL 自带的 indev 滚动逻辑（细节见 .c 顶部）。由此有三条约束：
 *
 * - 阈值和动画时长不再由本模块定。判定拖动的位移阈值是 indev 的 scroll_limit
 *   （lv_indev.c 里 LV_INDEV_DEF_SCROLL_LIMIT，默认 10px），吸附动画时长由
 *   lv_obj_scroll_by() 按屏高算出来，夹在 200~400ms。
 * - 视口铺满 parent 且始终可点击，收起时也一样（不可点击就找不到滚动对象，
 *   怎么拖都不动）。所以它会盖掉 parent 上排在它之前的兄弟对象的点击。壁纸
 *   这类纯展示对象没影响；真要点的东西请建在抽屉里，或者建在抽屉之后。
 * - parent 必须去掉 LV_OBJ_FLAG_SCROLLABLE，否则横向手势会被 parent 认领成
 *   横向滚动，indev_gesture() 就不再发 LV_EVENT_GESTURE 了。
 *
 * 手势轴锁定：视口只认纵向，横向划它完全不介入，页面照常用 LV_EVENT_GESTURE。
 * 反过来纵向滚动一旦开始，LVGL 自己会掐掉 LV_EVENT_GESTURE。页面的手势回调
 * 仍然建议先问一句 lv_lib_sheet_is_dragging()，因为松手后的吸附动画期间
 * LV_EVENT_GESTURE 是能发出来的。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LV_LIB_SHEET_DRAGGING = 0,     /*!< 正跟手移动，位置每帧在变 */
    LV_LIB_SHEET_SETTLED_OPEN,     /*!< 已停稳在完全展开位置 */
    LV_LIB_SHEET_SETTLED_CLOSED,   /*!< 已停稳在完全收起位置 */
} lv_lib_sheet_state_t;

typedef void (*lv_lib_sheet_state_cb_t)(lv_obj_t *sheet, lv_lib_sheet_state_t state);

/**
 * @brief 在 parent（通常是页面的 screen）上建一个下拉抽屉，初始为收起状态。
 *
 * 抽屉宽度跟随 parent，高度由 height 指定；收起时内容整体位于 parent 上方
 * 之外。本函数会顺手去掉 parent 的 LV_OBJ_FLAG_SCROLLABLE（见顶部约束）。
 *
 * 返回的是滚动视口，不是内容容器。往抽屉里加控件请用
 * lv_lib_sheet_get_content()；直接往返回值上加子对象会被当成滚动内容，
 * 打乱吸附点。
 *
 * @param parent  抽屉的父对象，一般是 screen
 * @param height  抽屉高度（像素）
 * @return 抽屉对象；失败返回 NULL
 */
lv_obj_t *lv_lib_sheet_create(lv_obj_t *parent, int32_t height);

/** @brief 取放内容的容器。往这里加子控件，不要直接往抽屉对象上加。 */
lv_obj_t *lv_lib_sheet_get_content(lv_obj_t *sheet);

/** @brief 直接设开合状态。anim 为 true 时走吸附动画（200~400ms，按屏高算）。 */
void lv_lib_sheet_set_open(lv_obj_t *sheet, bool open, bool anim);

/** @brief 是否处于（或正在动画去往）展开状态。 */
bool lv_lib_sheet_is_open(lv_obj_t *sheet);

/** @brief 是否正在跟手拖动或跑吸附动画。页面的横向手势回调应先查这个。 */
bool lv_lib_sheet_is_dragging(lv_obj_t *sheet);

/** @brief 注册状态回调，可传 NULL 取消。 */
void lv_lib_sheet_set_state_cb(lv_obj_t *sheet, lv_lib_sheet_state_cb_t cb);

#ifdef __cplusplus
}
#endif
