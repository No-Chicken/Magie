#pragma once

#include "app_bridge.h"
#include "lvgl.h"

void pomodoro_controller_build(lv_obj_t *screen);
void pomodoro_controller_destroy(void);
void pomodoro_controller_enter(void);
void pomodoro_controller_leave(void);
void pomodoro_controller_state(const app_ui_msg_t *message);
bool pomodoro_controller_render_icon(lv_obj_t *parent);
