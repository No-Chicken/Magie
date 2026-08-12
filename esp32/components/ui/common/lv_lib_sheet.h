#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Sheet motion is passive: the page-level gesture arena awards ownership,
   then drives these APIs. The sheet never installs a competing recognizer. */
#define LV_LIB_SHEET_ANIM_MS 250

typedef enum {
    LV_LIB_SHEET_DRAGGING = 0,
    LV_LIB_SHEET_SETTLED_OPEN,
    LV_LIB_SHEET_SETTLED_CLOSED,
} lv_lib_sheet_state_t;

typedef void (*lv_lib_sheet_state_cb_t)(
    lv_obj_t *sheet, lv_lib_sheet_state_t state);

lv_obj_t *lv_lib_sheet_create(lv_obj_t *parent, int32_t height);
lv_obj_t *lv_lib_sheet_get_content(lv_obj_t *sheet);
void lv_lib_sheet_set_open(lv_obj_t *sheet, bool open, bool animate);
bool lv_lib_sheet_is_open(lv_obj_t *sheet);
bool lv_lib_sheet_is_dragging(lv_obj_t *sheet);

/* Native controls have priority over the sheet drag owner. */
bool lv_lib_sheet_control_hit(lv_obj_t *sheet, lv_obj_t *target);

void lv_lib_sheet_drag_begin(lv_obj_t *sheet, int32_t origin_y);
void lv_lib_sheet_drag_update(lv_obj_t *sheet, int32_t point_y);
void lv_lib_sheet_drag_end(lv_obj_t *sheet, bool cancelled);
void lv_lib_sheet_set_state_cb(
    lv_obj_t *sheet, lv_lib_sheet_state_cb_t callback);

#ifdef __cplusplus
}
#endif
