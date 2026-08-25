#include "bsp_wallpaper_animation_core.h"

#include <string.h>

#define BSP_WALLPAPER_ANIMATION_TICKS_PER_SECOND 1200U
#define BSP_WALLPAPER_ANIMATION_US_PER_SECOND UINT64_C(1000000)

void bsp_wallpaper_animation_core_init(bsp_wallpaper_animation_core_t *core,
                                       uint32_t generation)
{
    if (core == NULL) {
        return;
    }
    memset(core, 0, sizeof(*core));
    core->generation = generation;
}

bool bsp_wallpaper_animation_core_reserve_decode(bsp_wallpaper_animation_core_t *core,
                                                 uint8_t *slot)
{
    if (core == NULL || slot == NULL || core->stop_requested) {
        return false;
    }
    for (uint8_t index = 0U; index < BSP_WALLPAPER_ANIMATION_SLOT_COUNT; ++index) {
        if (core->slots[index].state == BSP_WALLPAPER_ANIMATION_SLOT_FREE) {
            core->slots[index].state = BSP_WALLPAPER_ANIMATION_SLOT_DECODING;
            *slot = index;
            return true;
        }
    }
    return false;
}

bool bsp_wallpaper_animation_core_publish(bsp_wallpaper_animation_core_t *core,
                                          uint8_t slot, uint16_t duration_ticks,
                                          uint32_t *sequence)
{
    if (core == NULL || slot >= BSP_WALLPAPER_ANIMATION_SLOT_COUNT ||
        duration_ticks == 0U || core->stop_requested ||
        core->slots[slot].state != BSP_WALLPAPER_ANIMATION_SLOT_DECODING) {
        return false;
    }
    ++core->next_sequence;
    if (core->next_sequence == 0U) {
        ++core->next_sequence;
    }
    core->slots[slot].sequence = core->next_sequence;
    core->slots[slot].duration_ticks = duration_ticks;
    /* The wrapper publishes this state under its release lock. */
    core->slots[slot].state = BSP_WALLPAPER_ANIMATION_SLOT_READY;
    if (sequence != NULL) {
        *sequence = core->next_sequence;
    }
    return true;
}

static bool due(const bsp_wallpaper_animation_core_t *core, uint64_t now_us)
{
    return !core->clock_started || now_us >= core->deadline_us;
}

bool bsp_wallpaper_animation_core_poll(bsp_wallpaper_animation_core_t *core,
                                       uint64_t now_us, uint8_t *slot,
                                       uint32_t *sequence,
                                       uint16_t *duration_ticks)
{
    uint8_t candidate = BSP_WALLPAPER_ANIMATION_SLOT_COUNT;
    uint32_t candidate_sequence = UINT32_MAX;
    uint8_t newest = BSP_WALLPAPER_ANIMATION_SLOT_COUNT;
    uint32_t newest_sequence = 0U;
    if (core == NULL || slot == NULL || sequence == NULL ||
        duration_ticks == NULL || core->stop_requested) {
        return false;
    }
    if (core->clock_started && now_us < core->last_now_us) {
        now_us = core->last_now_us;
    }
    core->last_now_us = now_us;
    core->last_dropped_ready_frames = 0U;
    core->last_reanchored = false;
    for (uint8_t index = 0U; index < BSP_WALLPAPER_ANIMATION_SLOT_COUNT; ++index) {
        if (core->slots[index].state == BSP_WALLPAPER_ANIMATION_SLOT_READY &&
            core->slots[index].sequence < candidate_sequence) {
            candidate = index;
            candidate_sequence = core->slots[index].sequence;
        }
        if (core->slots[index].state == BSP_WALLPAPER_ANIMATION_SLOT_READY &&
            (newest == BSP_WALLPAPER_ANIMATION_SLOT_COUNT ||
             core->slots[index].sequence > newest_sequence)) {
            newest = index;
            newest_sequence = core->slots[index].sequence;
        }
    }
    if (candidate == BSP_WALLPAPER_ANIMATION_SLOT_COUNT || !due(core, now_us)) {
        return false;
    }
    uint64_t scaled = (uint64_t)core->slots[candidate].duration_ticks *
                                BSP_WALLPAPER_ANIMATION_US_PER_SECOND +
                            core->tick_remainder;
    uint64_t elapsed = scaled / BSP_WALLPAPER_ANIMATION_TICKS_PER_SECOND;
    if (core->clock_started && now_us > core->deadline_us &&
        now_us - core->deadline_us >= elapsed && newest != candidate) {
        for (uint8_t index = 0U;
             index < BSP_WALLPAPER_ANIMATION_SLOT_COUNT; ++index) {
            if (index != newest &&
                core->slots[index].state ==
                    BSP_WALLPAPER_ANIMATION_SLOT_READY) {
                core->slots[index].state = BSP_WALLPAPER_ANIMATION_SLOT_FREE;
                ++core->last_dropped_ready_frames;
                ++core->total_dropped_ready_frames;
            }
        }
        candidate = newest;
        scaled = (uint64_t)core->slots[candidate].duration_ticks *
                     BSP_WALLPAPER_ANIMATION_US_PER_SECOND +
                 core->tick_remainder;
        elapsed = scaled / BSP_WALLPAPER_ANIMATION_TICKS_PER_SECOND;
    }
    core->slots[candidate].state = BSP_WALLPAPER_ANIMATION_SLOT_DISPLAY;
    core->tick_remainder = (uint32_t)(scaled % BSP_WALLPAPER_ANIMATION_TICKS_PER_SECOND);
    if (core->clock_started) {
        if (now_us > core->deadline_us &&
            now_us - core->deadline_us >= elapsed) {
            core->deadline_us = now_us + elapsed;
            core->last_reanchored = true;
        } else {
            core->deadline_us += elapsed;
        }
    } else {
        core->deadline_us = now_us + elapsed;
    }
    core->clock_started = true;
    *slot = candidate;
    *sequence = core->slots[candidate].sequence;
    *duration_ticks = core->slots[candidate].duration_ticks;
    return true;
}

void bsp_wallpaper_animation_core_release(bsp_wallpaper_animation_core_t *core,
                                          uint8_t slot, uint32_t sequence)
{
    if (core == NULL || slot >= BSP_WALLPAPER_ANIMATION_SLOT_COUNT ||
        core->slots[slot].state != BSP_WALLPAPER_ANIMATION_SLOT_DISPLAY ||
        core->slots[slot].sequence != sequence) {
        return;
    }
    core->slots[slot].state = BSP_WALLPAPER_ANIMATION_SLOT_FREE;
}

void bsp_wallpaper_animation_core_request_stop(bsp_wallpaper_animation_core_t *core)
{
    if (core == NULL || core->stop_requested) {
        return;
    }
    core->stop_requested = true;
    ++core->generation;
    if (core->generation == 0U) {
        ++core->generation;
    }
}

bool bsp_wallpaper_animation_core_stop_requested(
    const bsp_wallpaper_animation_core_t *core)
{
    return core != NULL && core->stop_requested;
}
