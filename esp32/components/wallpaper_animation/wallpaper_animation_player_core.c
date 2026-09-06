#include "wallpaper_animation_player_core.h"

#include <string.h>

#define WALLPAPER_ANIMATION_TICKS_PER_SECOND 1200U
#define WALLPAPER_ANIMATION_US_PER_SECOND UINT64_C(1000000)

void wallpaper_animation_player_core_init(
    wallpaper_animation_player_core_t *core, uint32_t generation)
{
    if (core == NULL) {
        return;
    }
    memset(core, 0, sizeof(*core));
    core->generation = generation;
}

bool wallpaper_animation_player_core_reserve_load(
    wallpaper_animation_player_core_t *core, uint8_t *slot)
{
    if (core == NULL || slot == NULL || core->stop_requested) {
        return false;
    }
    for (uint8_t index = 0U; index < WALLPAPER_ANIMATION_PLAYER_SLOT_COUNT;
         ++index) {
        if (core->slots[index].state == WALLPAPER_ANIMATION_PLAYER_SLOT_FREE) {
            core->slots[index].state = WALLPAPER_ANIMATION_PLAYER_SLOT_LOADING;
            *slot = index;
            return true;
        }
    }
    return false;
}

bool wallpaper_animation_player_core_publish(
    wallpaper_animation_player_core_t *core, uint8_t slot,
    uint16_t duration_ticks, uint32_t *sequence)
{
    if (core == NULL || slot >= WALLPAPER_ANIMATION_PLAYER_SLOT_COUNT ||
        duration_ticks == 0U || core->stop_requested ||
        core->slots[slot].state != WALLPAPER_ANIMATION_PLAYER_SLOT_LOADING) {
        return false;
    }
    ++core->next_sequence;
    if (core->next_sequence == 0U) {
        ++core->next_sequence;
    }
    core->slots[slot].sequence = core->next_sequence;
    core->slots[slot].duration_ticks = duration_ticks;
    core->slots[slot].state = WALLPAPER_ANIMATION_PLAYER_SLOT_READY;
    if (sequence != NULL) {
        *sequence = core->next_sequence;
    }
    return true;
}

static bool due(const wallpaper_animation_player_core_t *core,
                uint64_t now_us)
{
    return !core->clock_started || now_us >= core->deadline_us;
}

bool wallpaper_animation_player_core_poll(
    wallpaper_animation_player_core_t *core, uint64_t now_us, uint8_t *slot,
    uint32_t *sequence, uint16_t *duration_ticks)
{
    uint8_t candidate = WALLPAPER_ANIMATION_PLAYER_SLOT_COUNT;
    uint32_t candidate_sequence = UINT32_MAX;
    uint8_t newest = WALLPAPER_ANIMATION_PLAYER_SLOT_COUNT;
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
    for (uint8_t index = 0U; index < WALLPAPER_ANIMATION_PLAYER_SLOT_COUNT;
         ++index) {
        if (core->slots[index].state == WALLPAPER_ANIMATION_PLAYER_SLOT_READY &&
            core->slots[index].sequence < candidate_sequence) {
            candidate = index;
            candidate_sequence = core->slots[index].sequence;
        }
        if (core->slots[index].state == WALLPAPER_ANIMATION_PLAYER_SLOT_READY &&
            (newest == WALLPAPER_ANIMATION_PLAYER_SLOT_COUNT ||
             core->slots[index].sequence > newest_sequence)) {
            newest = index;
            newest_sequence = core->slots[index].sequence;
        }
    }
    if (candidate == WALLPAPER_ANIMATION_PLAYER_SLOT_COUNT ||
        !due(core, now_us)) {
        return false;
    }
    uint64_t scaled =
        (uint64_t)core->slots[candidate].duration_ticks *
            WALLPAPER_ANIMATION_US_PER_SECOND +
        core->tick_remainder;
    uint64_t elapsed = scaled / WALLPAPER_ANIMATION_TICKS_PER_SECOND;
    if (core->clock_started && now_us > core->deadline_us &&
        now_us - core->deadline_us >= elapsed && newest != candidate) {
        for (uint8_t index = 0U;
             index < WALLPAPER_ANIMATION_PLAYER_SLOT_COUNT; ++index) {
            if (index != newest &&
                core->slots[index].state ==
                    WALLPAPER_ANIMATION_PLAYER_SLOT_READY) {
                core->slots[index].state = WALLPAPER_ANIMATION_PLAYER_SLOT_FREE;
                ++core->last_dropped_ready_frames;
                ++core->total_dropped_ready_frames;
            }
        }
        candidate = newest;
        scaled = (uint64_t)core->slots[candidate].duration_ticks *
                     WALLPAPER_ANIMATION_US_PER_SECOND +
                 core->tick_remainder;
        elapsed = scaled / WALLPAPER_ANIMATION_TICKS_PER_SECOND;
    }
    core->slots[candidate].state = WALLPAPER_ANIMATION_PLAYER_SLOT_DISPLAY;
    core->tick_remainder =
        (uint32_t)(scaled % WALLPAPER_ANIMATION_TICKS_PER_SECOND);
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

void wallpaper_animation_player_core_release(
    wallpaper_animation_player_core_t *core, uint8_t slot, uint32_t sequence)
{
    if (core == NULL || slot >= WALLPAPER_ANIMATION_PLAYER_SLOT_COUNT ||
        core->slots[slot].state != WALLPAPER_ANIMATION_PLAYER_SLOT_DISPLAY ||
        core->slots[slot].sequence != sequence) {
        return;
    }
    core->slots[slot].state = WALLPAPER_ANIMATION_PLAYER_SLOT_FREE;
}

void wallpaper_animation_player_core_request_stop(
    wallpaper_animation_player_core_t *core)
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

bool wallpaper_animation_player_core_stop_requested(
    const wallpaper_animation_player_core_t *core)
{
    return core != NULL && core->stop_requested;
}
