#pragma once

#include <stdint.h>

#include "lvgl.h"

void pomodoro_animation_progress(lv_obj_t *arc, int32_t value);
void pomodoro_animation_stop(lv_obj_t *arc);
