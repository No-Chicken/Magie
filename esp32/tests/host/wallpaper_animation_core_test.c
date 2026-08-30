#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "wallpaper_animation_player_core.h"

static void publish_frame(wallpaper_animation_player_core_t *core,
                          uint16_t duration_ticks, uint8_t *slot)
{
    assert(wallpaper_animation_player_core_reserve_load(core, slot));
    assert(core->slots[*slot].state == WALLPAPER_ANIMATION_PLAYER_SLOT_LOADING);
    assert(wallpaper_animation_player_core_publish(core, *slot, duration_ticks, NULL));
    assert(core->slots[*slot].state == WALLPAPER_ANIMATION_PLAYER_SLOT_READY);
}

static void present_and_release(wallpaper_animation_player_core_t *core,
                                uint64_t now_us, uint32_t expected_sequence,
                                uint16_t expected_duration_ticks,
                                uint64_t expected_deadline_us)
{
    uint8_t slot = 0U;
    uint32_t sequence = 0U;
    uint16_t duration_ticks = 0U;
    assert(wallpaper_animation_player_core_poll(core, now_us, &slot, &sequence,
                                                &duration_ticks));
    assert(core->slots[slot].state == WALLPAPER_ANIMATION_PLAYER_SLOT_DISPLAY);
    assert(sequence == expected_sequence);
    assert(duration_ticks == expected_duration_ticks);
    assert(core->deadline_us == expected_deadline_us);
    wallpaper_animation_player_core_release(core, slot, sequence);
    assert(core->slots[slot].state == WALLPAPER_ANIMATION_PLAYER_SLOT_FREE);
}

static void test_four_states_and_generation_sequence_fencing(void)
{
    wallpaper_animation_player_core_t core;
    uint8_t slot = 0U;
    uint32_t sequence = 0U;
    uint16_t duration = 0U;
    assert(WALLPAPER_ANIMATION_PLAYER_SLOT_FREE == 0);
    assert(WALLPAPER_ANIMATION_PLAYER_SLOT_LOADING == 1);
    assert(WALLPAPER_ANIMATION_PLAYER_SLOT_READY == 2);
    assert(WALLPAPER_ANIMATION_PLAYER_SLOT_DISPLAY == 3);
    wallpaper_animation_player_core_init(&core, 41U);
    assert(core.generation == 41U);
    publish_frame(&core, 120U, &slot);
    assert(wallpaper_animation_player_core_poll(&core, 0U, &slot, &sequence,
                                                &duration));
    wallpaper_animation_player_core_release(&core, slot, sequence + 1U);
    assert(core.slots[slot].state == WALLPAPER_ANIMATION_PLAYER_SLOT_DISPLAY);
    wallpaper_animation_player_core_release(&core, slot, sequence);
    assert(core.slots[slot].state == WALLPAPER_ANIMATION_PLAYER_SLOT_FREE);
    wallpaper_animation_player_core_request_stop(&core);
    assert(wallpaper_animation_player_core_stop_requested(&core));
    assert(core.generation == 42U);
    assert(!wallpaper_animation_player_core_reserve_load(&core, &slot));
    assert(!wallpaper_animation_player_core_poll(&core, 0U, &slot, &sequence,
                                                 &duration));
}

static void test_absolute_deadlines_and_fractional_remainder(void)
{
    static const uint16_t durations[] = {100U, 101U, 120U, 137U, 239U};
    wallpaper_animation_player_core_t core;
    uint64_t total_ticks = 0U;
    wallpaper_animation_player_core_init(&core, 1U);
    for (size_t index = 0U; index < sizeof(durations) / sizeof(durations[0]);
         ++index) {
        uint8_t slot = 0U;
        publish_frame(&core, durations[index], &slot);
        const uint64_t now_us = index == 0U ? 0U : core.deadline_us;
        total_ticks += durations[index];
        present_and_release(&core, now_us, (uint32_t)index + 1U,
                            durations[index],
                            total_ticks * UINT64_C(1000000) /
                                UINT64_C(1200));
    }
    assert(core.tick_remainder ==
           (uint32_t)(total_ticks * UINT64_C(1000000) % UINT64_C(1200)));
}

static void test_late_poll_drops_stale_ready_and_reanchors(void)
{
    wallpaper_animation_player_core_t core;
    uint8_t slots[WALLPAPER_ANIMATION_PLAYER_SLOT_COUNT];
    wallpaper_animation_player_core_init(&core, 2U);
    for (uint8_t index = 0U; index < WALLPAPER_ANIMATION_PLAYER_SLOT_COUNT;
         ++index) {
        publish_frame(&core, 240U, &slots[index]);
    }
    present_and_release(&core, 0U, 1U, 240U, UINT64_C(200000));
    present_and_release(&core, UINT64_C(650000), 3U, 240U,
                        UINT64_C(850000));
    assert(core.last_dropped_ready_frames == 1U);
    assert(core.total_dropped_ready_frames == 1U);
    assert(core.last_reanchored);
    uint8_t slot = 0U;
    publish_frame(&core, 240U, &slot);
    present_and_release(&core, UINT64_C(850000), 4U, 240U,
                        UINT64_C(1050000));
    assert(core.last_dropped_ready_frames == 0U);
    assert(!core.last_reanchored);
}

static void test_clock_regression_and_subframe_lateness_preserve_timeline(void)
{
    wallpaper_animation_player_core_t core;
    uint8_t slot = 0U;
    uint32_t sequence = 0U;
    uint16_t duration = 0U;
    wallpaper_animation_player_core_init(&core, 3U);
    publish_frame(&core, 240U, &slot);
    present_and_release(&core, UINT64_C(500000), 1U, 240U,
                        UINT64_C(700000));
    publish_frame(&core, 240U, &slot);
    assert(!wallpaper_animation_player_core_poll(
        &core, UINT64_C(100000), &slot, &sequence, &duration));
    present_and_release(&core, UINT64_C(750000), 2U, 240U,
                        UINT64_C(900000));
    assert(!core.last_reanchored);
}

int main(void)
{
    test_four_states_and_generation_sequence_fencing();
    test_absolute_deadlines_and_fractional_remainder();
    test_late_poll_drops_stale_ready_and_reanchors();
    test_clock_regression_and_subframe_lateness_preserve_timeline();
    puts("WALLPAPER_ANIMATION_CORE_TESTS_OK cases=4");
    return 0;
}
