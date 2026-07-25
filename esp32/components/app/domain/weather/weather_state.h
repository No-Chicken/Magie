#pragma once

#include <stdbool.h>

#include "weather_model.h"

typedef struct {
    weather_snapshot_t snapshot;
    bool open;
    bool has_snapshot;
    bool error;
} weather_state_t;

void weather_state_open(weather_state_t *state,
                        const weather_snapshot_t *snapshot);
void weather_state_close(weather_state_t *state);
const weather_snapshot_t *weather_state_snapshot(
    const weather_state_t *state);
bool weather_state_is_open(const weather_state_t *state);
