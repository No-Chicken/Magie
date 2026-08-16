#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    WALLPAPER_SESSION_CLOSER_IDLE = 0,
    WALLPAPER_SESSION_CLOSER_END_RETRY,
    WALLPAPER_SESSION_CLOSER_BEGIN_RETRY,
    WALLPAPER_SESSION_CLOSER_WAIT_BEGIN_ECHO,
    WALLPAPER_SESSION_CLOSER_UNAVAILABLE,
} wallpaper_navigation_session_closer_phase_t;

typedef struct {
    wallpaper_navigation_session_closer_phase_t phase;
    uint64_t ending_epoch, successor_epoch, timer_identity, next_due_ms;
    uint8_t attempts, reserved[7];
} wallpaper_navigation_session_closer_state_t;

void wallpaper_navigation_session_closer_init(void);
bool wallpaper_navigation_session_closer_request_end(
    uint64_t ending_epoch, uint64_t now_ms);
bool wallpaper_navigation_session_closer_request_begin(
    uint64_t successor_epoch, uint64_t now_ms);
void wallpaper_navigation_session_closer_tick(uint64_t now_ms);
void wallpaper_navigation_session_closer_observe_active(
    uint64_t active_session_epoch, uint64_t now_ms);
wallpaper_navigation_session_closer_state_t
wallpaper_navigation_session_closer_get_state(void);

#ifdef __cplusplus
}
#endif
