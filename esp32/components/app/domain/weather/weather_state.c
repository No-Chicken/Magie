#include "weather_state.h"

#include <stddef.h>

static uint64_t next_deadline(uint64_t now_ms)
{
    return UINT64_MAX - now_ms < WEATHER_ROTATE_INTERVAL_MS
               ? UINT64_MAX
               : now_ms + WEATHER_ROTATE_INTERVAL_MS;
}

static bool move(weather_state_t *state, int direction, uint64_t now_ms)
{
    if (state == NULL) {
        return false;
    }
    state->scene_index = weather_scene_move(state->scene_index, direction);
    state->rotate_due_ms = next_deadline(now_ms);
    return true;
}

void weather_state_init(weather_state_t *state, uint64_t now_ms)
{
    if (state == NULL) {
        return;
    }
    state->scene_index = 0U;
    state->rotate_due_ms = next_deadline(now_ms);
}

bool weather_state_next(weather_state_t *state, uint64_t now_ms)
{
    return move(state, 1, now_ms);
}

bool weather_state_previous(weather_state_t *state, uint64_t now_ms)
{
    return move(state, -1, now_ms);
}

bool weather_state_tick(weather_state_t *state, uint64_t now_ms)
{
    if (state == NULL || now_ms < state->rotate_due_ms) {
        return false;
    }
    return move(state, 1, now_ms);
}

size_t weather_state_scene_index(const weather_state_t *state)
{
    return state == NULL ? 0U : state->scene_index;
}
