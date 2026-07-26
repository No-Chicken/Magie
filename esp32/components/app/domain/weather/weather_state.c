#include "weather_state.h"

#include <stddef.h>
#include <string.h>

void weather_state_cancel_hold(weather_state_t *state)
{
    if (state == NULL) {
        return;
    }
    state->hold_started_ms = 0U;
    state->hold_elapsed_ms = 0U;
    state->hold_active = false;
    state->hold_complete = false;
}

void weather_state_open(weather_state_t *state,
                        const weather_snapshot_t *snapshot)
{
    if (state == NULL) {
        return;
    }
    memset(&state->snapshot, 0, sizeof(state->snapshot));
    state->open = true;
    state->has_snapshot = snapshot != NULL;
    state->error = snapshot == NULL;
    weather_state_cancel_hold(state);
    if (snapshot != NULL) {
        state->snapshot = *snapshot;
    }
}

void weather_state_close(weather_state_t *state)
{
    if (state == NULL) {
        return;
    }
    memset(&state->snapshot, 0, sizeof(state->snapshot));
    state->open = false;
    state->has_snapshot = false;
    state->error = false;
    weather_state_cancel_hold(state);
}

bool weather_state_begin_hold(weather_state_t *state, uint64_t now_ms)
{
    if (state == NULL || !state->open || state->hold_active) {
        return false;
    }
    state->hold_started_ms = now_ms;
    state->hold_elapsed_ms = 0U;
    state->hold_active = true;
    state->hold_complete = false;
    return true;
}

bool weather_state_update_hold(weather_state_t *state, uint64_t now_ms)
{
    if (state == NULL || !state->hold_active) {
        return false;
    }
    const uint64_t elapsed =
        now_ms >= state->hold_started_ms
            ? now_ms - state->hold_started_ms
            : 0U;
    state->hold_elapsed_ms =
        elapsed < WEATHER_HOLD_DURATION_MS
            ? elapsed
            : WEATHER_HOLD_DURATION_MS;
    state->hold_complete = elapsed >= WEATHER_HOLD_DURATION_MS;
    return true;
}

bool weather_state_release_hold(weather_state_t *state)
{
    if (state == NULL) {
        return false;
    }
    const bool complete = state->hold_active && state->hold_complete;
    weather_state_cancel_hold(state);
    return complete;
}

uint8_t weather_state_hold_percent(const weather_state_t *state)
{
    if (state == NULL || !state->hold_active) {
        return 0U;
    }
    return (uint8_t)((state->hold_elapsed_ms * UINT64_C(100)) /
                     WEATHER_HOLD_DURATION_MS);
}

const weather_snapshot_t *weather_state_snapshot(
    const weather_state_t *state)
{
    return state != NULL && state->open && state->has_snapshot &&
                   !state->error
               ? &state->snapshot
               : NULL;
}

bool weather_state_is_open(const weather_state_t *state)
{
    return state != NULL && state->open;
}
