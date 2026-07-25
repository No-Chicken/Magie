#include "pomodoro_state.h"

#include <stddef.h>

static bool phase_is_valid(pomodoro_phase_t phase)
{
    return phase >= POMODORO_PHASE_FOCUS && phase < POMODORO_PHASE_COUNT;
}

static void enter_phase(pomodoro_state_t *state, pomodoro_phase_t phase,
                        uint64_t now_ms)
{
    state->phase = phase;
    state->duration_ms = state->configured_duration_ms[phase];
    state->remaining_ms = state->duration_ms;
    state->running = false;
    state->last_tick_ms = now_ms;
}

static void complete_phase(pomodoro_state_t *state, uint64_t now_ms)
{
    if (state->phase == POMODORO_PHASE_FOCUS) {
        enter_phase(state,
                    state->focus_ordinal == 4U
                        ? POMODORO_PHASE_LONG_BREAK
                        : POMODORO_PHASE_SHORT_BREAK,
                    now_ms);
    } else if (state->phase == POMODORO_PHASE_SHORT_BREAK) {
        ++state->focus_ordinal;
        enter_phase(state, POMODORO_PHASE_FOCUS, now_ms);
    } else {
        state->focus_ordinal = 1U;
        enter_phase(state, POMODORO_PHASE_FOCUS, now_ms);
    }
}

void pomodoro_state_init(pomodoro_state_t *state, uint64_t now_ms)
{
    if (state == NULL) {
        return;
    }
    *state = (pomodoro_state_t){
        .phase = POMODORO_PHASE_FOCUS,
        .duration_ms = POMODORO_FOCUS_MS,
        .remaining_ms = POMODORO_FOCUS_MS,
        .configured_duration_ms = {
            POMODORO_FOCUS_MS,
            POMODORO_SHORT_BREAK_MS,
            POMODORO_LONG_BREAK_MS,
        },
        .focus_ordinal = 1U,
        .last_tick_ms = now_ms,
    };
}

bool pomodoro_state_advance(pomodoro_state_t *state, uint64_t now_ms)
{
    if (state == NULL || !state->running) {
        return false;
    }
    if (now_ms < state->last_tick_ms) {
        state->last_tick_ms = now_ms;
        return false;
    }
    const uint64_t elapsed = now_ms - state->last_tick_ms;
    if (elapsed == 0U) {
        return false;
    }
    state->last_tick_ms = now_ms;
    if (elapsed >= state->remaining_ms) {
        complete_phase(state, now_ms);
        return true;
    }
    state->remaining_ms -= (uint32_t)elapsed;
    return true;
}

bool pomodoro_state_toggle_running(pomodoro_state_t *state, uint64_t now_ms)
{
    if (state == NULL) {
        return false;
    }
    if (state->running) {
        (void)pomodoro_state_advance(state, now_ms);
        state->running = false;
    } else {
        state->running = true;
        state->last_tick_ms = now_ms;
    }
    return true;
}

bool pomodoro_state_reset(pomodoro_state_t *state, uint64_t now_ms)
{
    if (state == NULL) {
        return false;
    }
    state->remaining_ms = state->duration_ms;
    state->running = false;
    state->last_tick_ms = now_ms;
    return true;
}

bool pomodoro_state_pause(pomodoro_state_t *state, uint64_t now_ms)
{
    if (state == NULL) {
        return false;
    }
    if (state->running) {
        (void)pomodoro_state_advance(state, now_ms);
    }
    state->running = false;
    state->last_tick_ms = now_ms;
    return true;
}

bool pomodoro_state_set_phase_duration(pomodoro_state_t *state,
                                       pomodoro_phase_t phase,
                                       uint32_t duration_ms,
                                       uint64_t now_ms)
{
    if (state == NULL || !phase_is_valid(phase) ||
        duration_ms < 1000U || duration_ms > POMODORO_MAX_DURATION_MS) {
        return false;
    }
    state->configured_duration_ms[phase] = duration_ms;
    if (state->phase == phase) {
        enter_phase(state, phase, now_ms);
    }
    return true;
}

uint32_t pomodoro_state_configured_duration(const pomodoro_state_t *state,
                                            pomodoro_phase_t phase)
{
    return state != NULL && phase_is_valid(phase)
               ? state->configured_duration_ms[phase]
               : 0U;
}

bool pomodoro_state_hold_begin(pomodoro_state_t *state, uint64_t now_ms)
{
    if (state == NULL || state->hold_active) {
        return false;
    }
    state->hold_active = true;
    state->hold_ready = false;
    state->hold_percent = 0U;
    state->hold_started_ms = now_ms;
    return true;
}

bool pomodoro_state_hold_update(pomodoro_state_t *state, uint64_t now_ms)
{
    if (state == NULL || !state->hold_active) {
        return false;
    }
    if (now_ms < state->hold_started_ms) {
        state->hold_started_ms = now_ms;
    }
    const uint64_t elapsed = now_ms - state->hold_started_ms;
    const uint8_t percent =
        elapsed >= POMODORO_HOLD_MS
            ? 100U
            : (uint8_t)((elapsed * 100U) / POMODORO_HOLD_MS);
    const bool changed = percent != state->hold_percent;
    state->hold_percent = percent;
    state->hold_ready = percent == 100U;
    return changed;
}

bool pomodoro_state_hold_release(pomodoro_state_t *state)
{
    if (state == NULL || !state->hold_active) {
        return false;
    }
    const bool should_exit = state->hold_ready;
    pomodoro_state_hold_cancel(state);
    return should_exit;
}

void pomodoro_state_hold_cancel(pomodoro_state_t *state)
{
    if (state == NULL) {
        return;
    }
    state->hold_active = false;
    state->hold_ready = false;
    state->hold_percent = 0U;
    state->hold_started_ms = 0U;
}
