#pragma once
#include "lvgl.h"
#include "tinyrt_runtime.h"

/* 仅 LVGL 所在线程调用，帧数据由 TinyRT 校验。
 * 借用的命令与像素须在整个调用期间保持有效且不可修改；
 * 函数等待 Canvas 绘制完成后返回，调用方此时才能释放或复用帧。 */
void ui_app_draw_frame(lv_obj_t *canvas, const tinyrt_frame_t *frame,
                       int32_t width, int32_t height);
/* region 为画布内的有效区域，NULL 表示完整重绘。命令未变时调用方可
 * 仅刷新图像区域；可省略被不透明图像完整覆盖的前序命令，
 * 其余命令仍按原顺序绘制，保留覆盖关系。借用期与完整重绘相同。 */
void ui_app_draw_frame_region(lv_obj_t *canvas, const tinyrt_frame_t *frame,
                              int32_t width, int32_t height, const lv_area_t *region);

bool ui_app_draw_native_frame(lv_obj_t *canvas,const tinyrt_frame_t *frame,
                              int32_t width,int32_t height,bool force_full);
bool ui_app_draw_native_strip(const tinyrt_frame_t *frame,uint16_t *pixels,uint32_t stride,
                              uint32_t width,uint32_t height,uint32_t y,uint32_t rows,
                              lv_display_t *display);
bool ui_app_draw_native_region(const tinyrt_frame_t *frame,uint16_t *pixels,uint32_t stride,
                               uint32_t width,uint32_t height,uint32_t x,uint32_t y,
                               uint32_t region_width,uint32_t rows,lv_display_t *display);
bool ui_app_draw_native_prepared_region(const tinyrt_gfx_render_context_t *prepared,
    uint16_t *pixels,uint32_t stride,uint32_t x,uint32_t y,uint32_t width,uint32_t rows,
    lv_display_t *display);
