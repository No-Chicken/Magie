/*
 * lv_lib_sheet —— 从屏幕顶部下拉的抽屉面板（跟手拖动 + 松手吸附）。
 *
 * 只管「怎么动」，完全不知道抽屉里装了什么：内容由调用方往
 * lv_lib_sheet_get_content() 返回的容器里自己塞。想知道该不该开背景模糊之类
 * 的，注册 state_cb 听状态变化，抽屉本身不认识模糊这个概念。
 *
 * 手势轴锁定：抽屉要竖着拖，而同一个页面上往往还有横向滑动（比如换壁纸）。
 * 按下后位移超过 LV_LIB_SHEET_DRAG_THRESHOLD 时，本次手势被锁定到位移更大的
 * 那个轴上，另一个轴直到抬手都不再响应。所以斜着划一定只会触发一件事。横向
 * 锁定时抽屉完全不介入，页面可以照常用 LV_EVENT_GESTURE；页面在自己的手势
 * 回调里应该先问一句 lv_lib_sheet_is_dragging()，正在竖拖就别再处理横向。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 手势被判定为「拖动」所需的最小位移（像素）。低于它不锁轴，避免点击被误判成拖。 */
#define LV_LIB_SHEET_DRAG_THRESHOLD  (10)

/** 吸附动画时长（毫秒）。 */
#define LV_LIB_SHEET_ANIM_MS         (250)

typedef enum {
    LV_LIB_SHEET_DRAGGING = 0,     /*!< 正跟手移动，位置每帧在变 */
    LV_LIB_SHEET_SETTLED_OPEN,     /*!< 已停稳在完全展开位置 */
    LV_LIB_SHEET_SETTLED_CLOSED,   /*!< 已停稳在完全收起位置 */
} lv_lib_sheet_state_t;

typedef void (*lv_lib_sheet_state_cb_t)(lv_obj_t *sheet, lv_lib_sheet_state_t state);

/**
 * @brief 在 parent（通常是页面的 screen）上建一个下拉抽屉，初始为收起状态。
 *
 * 抽屉宽度跟随 parent，高度由 height 指定；收起时整体位于屏幕上方之外。
 * 手势监听挂在 parent 上（收起时抽屉在屏幕外，自己收不到触摸），因此
 * parent 上覆盖全屏的子对象（壁纸等）必须去掉 LV_OBJ_FLAG_CLICKABLE，
 * 否则触摸会被它们吃掉、传不到 parent。
 *
 * @param parent  抽屉的父对象，一般是 screen
 * @param height  抽屉高度（像素）
 * @return 抽屉对象；失败返回 NULL
 */
lv_obj_t *lv_lib_sheet_create(lv_obj_t *parent, int32_t height);

/** @brief 取放内容的容器。往这里加子控件，不要直接往抽屉对象上加。 */
lv_obj_t *lv_lib_sheet_get_content(lv_obj_t *sheet);

/** @brief 直接设开合状态。anim 为 true 时走 LV_LIB_SHEET_ANIM_MS 的动画。 */
void lv_lib_sheet_set_open(lv_obj_t *sheet, bool open, bool anim);

/** @brief 是否处于（或正在动画去往）展开状态。 */
bool lv_lib_sheet_is_open(lv_obj_t *sheet);

/** @brief 当前是否正在竖向跟手拖动。页面的横向手势回调应先查这个。 */
bool lv_lib_sheet_is_dragging(lv_obj_t *sheet);

/** @brief 注册状态回调，可传 NULL 取消。 */
void lv_lib_sheet_set_state_cb(lv_obj_t *sheet, lv_lib_sheet_state_cb_t cb);

#ifdef __cplusplus
}
#endif
