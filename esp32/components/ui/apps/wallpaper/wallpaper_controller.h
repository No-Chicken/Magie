#pragma once

#include "app_events.h"
#include "lvgl.h"

void wallpaper_controller_build(lv_obj_t *screen);
void wallpaper_controller_destroy(void);
void wallpaper_controller_enter(void);
void wallpaper_controller_leave(void);
void wallpaper_controller_state(const app_ui_msg_t *message);
bool wallpaper_controller_render_icon(lv_obj_t *parent);
