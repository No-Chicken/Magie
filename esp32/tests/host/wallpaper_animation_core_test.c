#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "bsp_wallpaper_animation_core.h"

static void present_and_release(
    bsp_wallpaper_animation_core_t *core, uint64_t now_us,
    uint32_t expected_sequence, uint64_t expected_deadline_us)
{
    uint8_t slot = 0U;
    uint32_t sequence = 0U;
    uint16_t duration_ticks = 0U;
    assert(bsp_wallpaper_animation_core_poll(
        core, now_us, &slot, &sequence, &duration_ticks));
    assert(sequence == expected_sequence);
    assert(duration_ticks == 240U);
    assert(core->deadline_us == expected_deadline_us);
    bsp_wallpaper_animation_core_release(core, slot, sequence);
}

static void publish_240_tick_frame(
    bsp_wallpaper_animation_core_t *core, uint8_t *slot)
{
    assert(bsp_wallpaper_animation_core_reserve_decode(core, slot));
    assert(bsp_wallpaper_animation_core_publish(core, *slot, 240U, NULL));
}

static void test_ten_frames_use_absolute_two_second_timeline(void)
{
    bsp_wallpaper_animation_core_t core;
    bsp_wallpaper_animation_core_init(&core, 1U);
    for (uint32_t frame = 0U; frame < 10U; ++frame) {
        uint8_t slot = 0U;
        publish_240_tick_frame(&core, &slot);
        const uint64_t now_us = frame == 0U ? 0U : core.deadline_us;
        present_and_release(
            &core, now_us, frame + 1U,
            (uint64_t)(frame + 1U) * UINT64_C(200000));
    }
    assert(core.deadline_us == UINT64_C(2000000));
    assert(core.total_dropped_ready_frames == 0U);
}

static void test_full_frame_lateness_drops_stale_presentation_and_reanchors(void)
{
    bsp_wallpaper_animation_core_t core;
    uint8_t slots[BSP_WALLPAPER_ANIMATION_SLOT_COUNT];
    bsp_wallpaper_animation_core_init(&core, 2U);
    for (uint8_t index = 0U;
         index < BSP_WALLPAPER_ANIMATION_SLOT_COUNT; ++index) {
        publish_240_tick_frame(&core, &slots[index]);
    }
    present_and_release(&core, 0U, 1U, UINT64_C(200000));

    present_and_release(
        &core, UINT64_C(650000), 3U, UINT64_C(850000));
    assert(core.last_dropped_ready_frames == 1U);
    assert(core.total_dropped_ready_frames == 1U);
    assert(core.last_reanchored);

    uint8_t slot = 0U;
    publish_240_tick_frame(&core, &slot);
    present_and_release(
        &core, UINT64_C(850000), 4U, UINT64_C(1050000));
    assert(core.last_dropped_ready_frames == 0U);
    assert(!core.last_reanchored);
}

static void test_subframe_lateness_does_not_move_absolute_timeline(void)
{
    bsp_wallpaper_animation_core_t core;
    uint8_t slot = 0U;
    bsp_wallpaper_animation_core_init(&core, 3U);
    publish_240_tick_frame(&core, &slot);
    present_and_release(&core, 0U, 1U, UINT64_C(200000));
    publish_240_tick_frame(&core, &slot);
    present_and_release(
        &core, UINT64_C(250000), 2U, UINT64_C(400000));
    assert(!core.last_reanchored);
}

static void test_legal_ten_fps_duration_uses_exact_120_tick_timeline(void)
{
    bsp_wallpaper_animation_core_t core;
    bsp_wallpaper_animation_core_init(&core, 4U);
    for (uint32_t frame = 0U; frame < 10U; ++frame) {
        uint8_t slot = 0U;
        uint32_t sequence = 0U;
        uint16_t duration_ticks = 0U;
        assert(bsp_wallpaper_animation_core_reserve_decode(&core, &slot));
        assert(bsp_wallpaper_animation_core_publish(
            &core, slot, 120U, NULL));
        const uint64_t now_us = frame == 0U ? 0U : core.deadline_us;
        assert(bsp_wallpaper_animation_core_poll(
            &core, now_us, &slot, &sequence, &duration_ticks));
        assert(duration_ticks == 120U);
        assert(core.deadline_us ==
               (uint64_t)(frame + 1U) * UINT64_C(100000));
        bsp_wallpaper_animation_core_release(&core, slot, sequence);
    }
    assert(core.deadline_us == UINT64_C(1000000));
}

static void test_variable_legal_durations_preserve_fractional_ticks(void)
{
    static const uint16_t durations[] = {100U, 101U, 120U, 137U, 239U};
    bsp_wallpaper_animation_core_t core;
    bsp_wallpaper_animation_core_init(&core, 5U);
    uint64_t total_ticks = 0U;
    for (size_t index = 0U; index < sizeof(durations) / sizeof(durations[0]);
         ++index) {
        uint8_t slot = 0U;
        uint32_t sequence = 0U;
        uint16_t duration_ticks = 0U;
        assert(bsp_wallpaper_animation_core_reserve_decode(&core, &slot));
        assert(bsp_wallpaper_animation_core_publish(
            &core, slot, durations[index], NULL));
        const uint64_t now_us = index == 0U ? 0U : core.deadline_us;
        assert(bsp_wallpaper_animation_core_poll(
            &core, now_us, &slot, &sequence, &duration_ticks));
        total_ticks += durations[index];
        assert(duration_ticks == durations[index]);
        assert(core.deadline_us == total_ticks * UINT64_C(1000000) / 1200U);
        bsp_wallpaper_animation_core_release(&core, slot, sequence);
    }
}

int main(void)
{
    test_ten_frames_use_absolute_two_second_timeline();
    test_full_frame_lateness_drops_stale_presentation_and_reanchors();
    test_subframe_lateness_does_not_move_absolute_timeline();
    test_legal_ten_fps_duration_uses_exact_120_tick_timeline();
    test_variable_legal_durations_preserve_fractional_ticks();
    puts("WALLPAPER_ANIMATION_CORE_TESTS_OK cases=5");
    return 0;
}
