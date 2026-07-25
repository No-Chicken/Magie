#pragma once

#include <stdint.h>

#include "lvgl.h"

typedef struct {
    lv_obj_t *primary;
    lv_obj_t *secondary;
    lv_obj_t *tertiary;
    lv_obj_t *particles[6];
    uint8_t particle_count;
} weather_animation_targets_t;

void weather_animation_start(const weather_animation_targets_t *targets,
                             uint8_t scene_index);
void weather_animation_stop(const weather_animation_targets_t *targets);
