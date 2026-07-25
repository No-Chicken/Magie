#include "weather_state.h"

#include <stddef.h>
#include <string.h>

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
