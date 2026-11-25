#pragma once
#include "ui_app_font.h"
#include "tinyrt_runtime.h"
#include <stdbool.h>

/* UI 线程同步呈现独立原生帧。失败返回 false，调用方完整恢复 Canvas。
 * 返回前等待全部面板传输；函数不持有 frame 或资源指针。 */
bool ui_app_present_frame(lv_obj_t *canvas,const tinyrt_frame_t *frame,
                          int32_t width,int32_t height,bool force_full,const ui_app_fonts_t *fonts);
void ui_app_present_stop(lv_obj_t *canvas);
