#pragma once

#include <stdbool.h>
#include <stdint.h>

#define BSP_WALLPAPER_ANIMATION_SLOT_COUNT 3U

typedef enum {
    BSP_WALLPAPER_ANIMATION_SLOT_FREE = 0,
    BSP_WALLPAPER_ANIMATION_SLOT_DECODING,
    BSP_WALLPAPER_ANIMATION_SLOT_READY,
    BSP_WALLPAPER_ANIMATION_SLOT_DISPLAY,
} bsp_wallpaper_animation_slot_state_t;

typedef struct {
    bsp_wallpaper_animation_slot_state_t state;
    uint32_t sequence;
    uint16_t duration_ticks;
} bsp_wallpaper_animation_core_slot_t;

typedef struct {
    bsp_wallpaper_animation_core_slot_t slots[BSP_WALLPAPER_ANIMATION_SLOT_COUNT];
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
} bsp_wallpaper_animation_core_t;

void bsp_wallpaper_animation_core_init(bsp_wallpaper_animation_core_t *core,
                                       uint32_t generation);
bool bsp_wallpaper_animation_core_reserve_decode(bsp_wallpaper_animation_core_t *core,
                                                 uint8_t *slot);
bool bsp_wallpaper_animation_core_publish(bsp_wallpaper_animation_core_t *core,
                                          uint8_t slot, uint16_t duration_ticks,
                                          uint32_t *sequence);
bool bsp_wallpaper_animation_core_poll(bsp_wallpaper_animation_core_t *core,
                                       uint64_t now_us, uint8_t *slot,
                                       uint32_t *sequence,
                                       uint16_t *duration_ticks);
void bsp_wallpaper_animation_core_release(bsp_wallpaper_animation_core_t *core,
                                          uint8_t slot, uint32_t sequence);
void bsp_wallpaper_animation_core_request_stop(bsp_wallpaper_animation_core_t *core);
bool bsp_wallpaper_animation_core_stop_requested(
    const bsp_wallpaper_animation_core_t *core);
