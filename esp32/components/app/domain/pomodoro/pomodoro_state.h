#pragma once

#include <stdbool.h>
#include <stdint.h>

enum {
    POMODORO_FOCUS_MS = 25U * 60U * 1000U,
    POMODORO_SHORT_BREAK_MS = 5U * 60U * 1000U,
    POMODORO_LONG_BREAK_MS = 15U * 60U * 1000U,
    POMODORO_MAX_DURATION_MS = (99U * 60U + 59U) * 1000U,
    POMODORO_HOLD_MS = 2000U,
};

typedef enum {
    POMODORO_PHASE_FOCUS = 0,
    POMODORO_PHASE_SHORT_BREAK,
    POMODORO_PHASE_LONG_BREAK,
    POMODORO_PHASE_COUNT,
} pomodoro_phase_t;

typedef struct {
    pomodoro_phase_t phase;
    bool running;
    uint32_t duration_ms;
    uint32_t remaining_ms;
    uint32_t configured_duration_ms[POMODORO_PHASE_COUNT];
    uint8_t focus_ordinal;
    uint64_t last_tick_ms;
    bool hold_active;
    bool hold_ready;
    uint8_t hold_percent;
    uint64_t hold_started_ms;
} pomodoro_state_t;

void pomodoro_state_init(pomodoro_state_t *state, uint64_t now_ms);
bool pomodoro_state_toggle_running(pomodoro_state_t *state, uint64_t now_ms);
bool pomodoro_state_reset(pomodoro_state_t *state, uint64_t now_ms);
bool pomodoro_state_pause(pomodoro_state_t *state, uint64_t now_ms);
bool pomodoro_state_set_phase_duration(pomodoro_state_t *state,
                                       pomodoro_phase_t phase,
                                       uint32_t duration_ms,
                                       uint64_t now_ms);
uint32_t pomodoro_state_configured_duration(const pomodoro_state_t *state,
                                            pomodoro_phase_t phase);
bool pomodoro_state_advance(pomodoro_state_t *state, uint64_t now_ms);
bool pomodoro_state_hold_begin(pomodoro_state_t *state, uint64_t now_ms);
bool pomodoro_state_hold_update(pomodoro_state_t *state, uint64_t now_ms);
bool pomodoro_state_hold_release(pomodoro_state_t *state);
void pomodoro_state_hold_cancel(pomodoro_state_t *state);
