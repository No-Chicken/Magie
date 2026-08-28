#pragma once

#include "app_bridge.h"
#include "lvgl.h"

void weather_controller_build(lv_obj_t *screen);
void weather_controller_destroy(void);
void weather_controller_enter(void);
void weather_controller_leave(void);
void weather_controller_state(const app_ui_msg_t *message);
bool weather_controller_render_icon(lv_obj_t *parent);
