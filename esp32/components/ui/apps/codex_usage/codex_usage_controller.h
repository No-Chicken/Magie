#pragma once

#include "app_events.h"
#include "lvgl.h"

void codex_usage_controller_build(lv_obj_t *screen);
void codex_usage_controller_destroy(void);
void codex_usage_controller_enter(void);
void codex_usage_controller_leave(void);
void codex_usage_controller_state(const app_ui_msg_t *message);
bool codex_usage_controller_render_icon(lv_obj_t *parent);
