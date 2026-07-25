#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "weather_scene.h"

#define WEATHER_ROTATE_INTERVAL_MS UINT64_C(7000)

typedef struct {
    size_t scene_index;
    uint64_t rotate_due_ms;
} weather_state_t;

void weather_state_init(weather_state_t *state, uint64_t now_ms);
bool weather_state_next(weather_state_t *state, uint64_t now_ms);
bool weather_state_previous(weather_state_t *state, uint64_t now_ms);
bool weather_state_tick(weather_state_t *state, uint64_t now_ms);
size_t weather_state_scene_index(const weather_state_t *state);
