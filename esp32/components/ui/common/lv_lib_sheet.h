/* 三位置纵向 Sheet：只负责滚动，业务内容由 Home 装配。 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

typedef enum {
    LV_LIB_SHEET_POS_TOP,
    LV_LIB_SHEET_POS_HOME,
    LV_LIB_SHEET_POS_BOTTOM,
} lv_lib_sheet_position_t;

typedef enum {
    LV_LIB_SHEET_MOVING,
    LV_LIB_SHEET_SETTLED_TOP,
    LV_LIB_SHEET_SETTLED_HOME,
    LV_LIB_SHEET_SETTLED_BOTTOM,
} lv_lib_sheet_state_t;

typedef void (*lv_lib_sheet_state_cb_t)(lv_obj_t *, lv_lib_sheet_state_t);

/* 返回全父容器的可点击视口；请勿直接增加视口的子对象（它们是吸附点）。 */
lv_obj_t *lv_lib_sheet_create(lv_obj_t *parent, int32_t height);
lv_obj_t *lv_lib_sheet_get_top_content(lv_obj_t *sheet);
lv_obj_t *lv_lib_sheet_get_bottom_content(lv_obj_t *sheet);
void lv_lib_sheet_set_position(lv_obj_t *sheet, lv_lib_sheet_position_t pos, bool anim);
bool lv_lib_sheet_is_home(lv_obj_t *sheet);
bool lv_lib_sheet_is_moving(lv_obj_t *sheet);
/* Home destroy 时先传 NULL，旧 screen 动画期间不得通知新一轮 Home。 */
void lv_lib_sheet_set_state_cb(lv_obj_t *sheet, lv_lib_sheet_state_cb_t cb);
