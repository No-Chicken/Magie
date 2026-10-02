#pragma once
#include "lvgl.h"

/* 仿真专用圆屏边界，不修改生产 screen 或页面布局。调用者持 LVGL 锁。 */
bool simulator_round_display_init(lv_display_t *display);
void simulator_round_display_mask_snapshot(lv_draw_buf_t *snapshot);
