#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "weather_model.h"

#define WEATHER_HOLD_DURATION_MS UINT64_C(2000)

typedef struct {
    weather_snapshot_t snapshot;
    uint64_t hold_started_ms;
    uint64_t hold_elapsed_ms;
    bool open;
    bool has_snapshot;
    bool error;
    bool hold_active;
    bool hold_complete;
} weather_state_t;

void weather_state_open(weather_state_t *state,
                        const weather_snapshot_t *snapshot);
void weather_state_close(weather_state_t *state);
bool weather_state_begin_hold(weather_state_t *state, uint64_t now_ms);
bool weather_state_update_hold(weather_state_t *state, uint64_t now_ms);
bool weather_state_release_hold(weather_state_t *state);
void weather_state_cancel_hold(weather_state_t *state);
uint8_t weather_state_hold_percent(const weather_state_t *state);
const weather_snapshot_t *weather_state_snapshot(
    const weather_state_t *state);
bool weather_state_is_open(const weather_state_t *state);
