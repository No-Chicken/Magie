#ifndef EEBADGE_WALLPAPER_ANIMATION_PLAYER_CORE_H
#define EEBADGE_WALLPAPER_ANIMATION_PLAYER_CORE_H

#include <stdbool.h>
#include <stdint.h>

#define WALLPAPER_ANIMATION_PLAYER_SLOT_COUNT 3U

typedef enum {
    WALLPAPER_ANIMATION_PLAYER_SLOT_FREE = 0,
    WALLPAPER_ANIMATION_PLAYER_SLOT_LOADING,
    WALLPAPER_ANIMATION_PLAYER_SLOT_READY,
    WALLPAPER_ANIMATION_PLAYER_SLOT_DISPLAY,
} wallpaper_animation_player_slot_state_t;

typedef struct {
    wallpaper_animation_player_slot_state_t state;
    uint32_t sequence;
    uint16_t duration_ticks;
} wallpaper_animation_player_core_slot_t;

typedef struct {
    wallpaper_animation_player_core_slot_t
        slots[WALLPAPER_ANIMATION_PLAYER_SLOT_COUNT];
    uint32_t generation;
    uint32_t next_sequence;
    uint64_t deadline_us;
    uint32_t tick_remainder;
    uint64_t last_now_us;
    uint32_t total_dropped_ready_frames;
    uint16_t last_dropped_ready_frames;
    bool last_reanchored;
    bool clock_started;
    bool stop_requested;
} wallpaper_animation_player_core_t;

void wallpaper_animation_player_core_init(
    wallpaper_animation_player_core_t *core, uint32_t generation);
bool wallpaper_animation_player_core_reserve_load(
    wallpaper_animation_player_core_t *core, uint8_t *slot);
bool wallpaper_animation_player_core_publish(
    wallpaper_animation_player_core_t *core, uint8_t slot,
    uint16_t duration_ticks, uint32_t *sequence);
bool wallpaper_animation_player_core_poll(
    wallpaper_animation_player_core_t *core, uint64_t now_us, uint8_t *slot,
    uint32_t *sequence, uint16_t *duration_ticks);
void wallpaper_animation_player_core_release(
    wallpaper_animation_player_core_t *core, uint8_t slot, uint32_t sequence);
void wallpaper_animation_player_core_request_stop(
    wallpaper_animation_player_core_t *core);
bool wallpaper_animation_player_core_stop_requested(
    const wallpaper_animation_player_core_t *core);

#endif
