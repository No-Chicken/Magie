#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "eebadge/wallpaper_animation.h"
#include "eebadge/wallpaper_animation_player.h"
#include "fake_runtime.h"

#define HEADER_BYTES 64U
#define ENTRY_BYTES 16U
#define FRAME_COUNT 2U
#define PAYLOAD_OFFSET (HEADER_BYTES + FRAME_COUNT * ENTRY_BYTES)
#define PACKAGE_BYTES (PAYLOAD_OFFSET + FRAME_COUNT * WALLPAPER_ANIMATION_FRAME_BYTES)

static uint8_t s_package[PACKAGE_BYTES];
static wallpaper_animation_player_t *s_hook_player;
static size_t s_worker_done_observations;

extern void *bsp_wallpaper_host_alloc(size_t bytes);
extern void bsp_wallpaper_host_free(void *pixels);

void *wallpaper_animation_host_alloc(size_t bytes)
{
    return bsp_wallpaper_host_alloc(bytes);
}

void wallpaper_animation_host_free(void *pixels)
{
    bsp_wallpaper_host_free(pixels);
}

static void put_u16(uint8_t *bytes, uint32_t offset, uint16_t value)
{
    bytes[offset] = (uint8_t)value;
    bytes[offset + 1U] = (uint8_t)(value >> 8U);
}

static void put_u32(uint8_t *bytes, uint32_t offset, uint32_t value)
{
    bytes[offset] = (uint8_t)value;
    bytes[offset + 1U] = (uint8_t)(value >> 8U);
    bytes[offset + 2U] = (uint8_t)(value >> 16U);
    bytes[offset + 3U] = (uint8_t)(value >> 24U);
}

static uint32_t crc32(const uint8_t *bytes, size_t length)
{
    uint32_t crc = UINT32_C(0xffffffff);
    for (size_t index = 0U; index < length; ++index) {
        crc ^= bytes[index];
        for (uint32_t bit = 0U; bit < 8U; ++bit) {
            crc = (crc >> 1U) ^
                  ((crc & 1U) != 0U ? UINT32_C(0xedb88320) : 0U);
        }
    }
    return ~crc;
}

static uint8_t expected_pixel_byte(uint16_t frame, uint32_t offset)
{
    return (uint8_t)((uint32_t)frame * 71U + offset * 13U + offset / 257U);
}

static void make_package(void)
{
    static const uint16_t durations[FRAME_COUNT] = {120U, 240U};
    memset(s_package, 0, sizeof(s_package));
    for (uint16_t frame = 0U; frame < FRAME_COUNT; ++frame) {
        uint8_t *pixels = &s_package[PAYLOAD_OFFSET +
                                    (uint32_t)frame *
                                        WALLPAPER_ANIMATION_FRAME_BYTES];
        for (uint32_t offset = 0U; offset < WALLPAPER_ANIMATION_FRAME_BYTES;
             ++offset) {
            pixels[offset] = expected_pixel_byte(frame, offset);
        }
        const uint32_t entry = HEADER_BYTES + (uint32_t)frame * ENTRY_BYTES;
        put_u32(s_package, entry,
                PAYLOAD_OFFSET +
                    (uint32_t)frame * WALLPAPER_ANIMATION_FRAME_BYTES);
        put_u32(s_package, entry + 4U, WALLPAPER_ANIMATION_FRAME_BYTES);
        put_u16(s_package, entry + 8U, durations[frame]);
        put_u32(s_package, entry + 12U,
                crc32(pixels, WALLPAPER_ANIMATION_FRAME_BYTES));
    }
    memcpy(s_package, "EEPA", 4U);
    s_package[4] = WALLPAPER_ANIMATION_FORMAT_VERSION;
    s_package[5] = 1U;
    put_u16(s_package, 8U, WALLPAPER_ANIMATION_WIDTH);
    put_u16(s_package, 10U, WALLPAPER_ANIMATION_HEIGHT);
    put_u16(s_package, 12U, FRAME_COUNT);
    put_u16(s_package, 14U, ENTRY_BYTES);
    put_u32(s_package, 16U, 360U);
    put_u32(s_package, 20U, HEADER_BYTES);
    put_u32(s_package, 24U, PAYLOAD_OFFSET);
    put_u32(s_package, 28U, PACKAGE_BYTES);
    put_u32(s_package, 32U, WALLPAPER_ANIMATION_FRAME_BYTES);
    put_u32(s_package, 36U, crc32(s_package, 36U));
    fake_runtime_animation_set_blob(s_package, sizeof(s_package));
}

static void assert_frame_pattern(const uint8_t *pixels, uint16_t frame)
{
    assert(pixels != NULL);
    assert(((uintptr_t)pixels & (uintptr_t)15U) == 0U);
    static const uint32_t probes[] = {
        0U, 1U, 257U, 4095U, WALLPAPER_ANIMATION_FRAME_BYTES - 1U};
    for (size_t index = 0U; index < sizeof(probes) / sizeof(probes[0]);
         ++index) {
        assert(pixels[probes[index]] == expected_pixel_byte(frame, probes[index]));
    }
}

static wallpaper_animation_player_t *start_player(uint32_t generation)
{
    wallpaper_animation_player_t *player = NULL;
    fake_runtime_reset();
    make_package();
    assert(wallpaper_animation_player_start(
               "wp_00000001.bin", generation, &player, NULL) == ESP_OK);
    assert(player != NULL);
    assert(fake_runtime_allocation_count() == 3U);
    assert(fake_runtime_live_allocations() == 3U);
    assert(fake_runtime_animation_record_live_allocations() == 0U);
    assert(fake_runtime_read_count() == 1U + FRAME_COUNT);
    assert(fake_runtime_read_bytes() == HEADER_BYTES + FRAME_COUNT * ENTRY_BYTES);
    return player;
}

static void stop_and_destroy(wallpaper_animation_player_t *player,
                             wallpaper_animation_player_diagnostics_t *diagnostics)
{
    wallpaper_animation_player_request_stop(player);
    assert(wallpaper_animation_player_take_stopped(player, diagnostics));
    assert(fake_runtime_live_allocations() == 0U);
    assert(fake_runtime_task_create_count() ==
           fake_runtime_task_delete_count());
    wallpaper_animation_player_destroy(player);
}

static void test_cover_is_one_aligned_raw_allocation_and_one_frame_read(void)
{
    wallpaper_animation_cover_t cover = {0};
    fake_runtime_reset();
    make_package();
    assert(wallpaper_animation_cover_load(
               "wp_00000001.bin", &cover, NULL) == ESP_OK);
    assert(cover.bytes == WALLPAPER_ANIMATION_FRAME_BYTES);
    assert(fake_runtime_allocation_count() == 1U);
    assert(fake_runtime_live_allocations() == 1U);
    assert(fake_runtime_animation_record_live_allocations() == 0U);
    assert(fake_runtime_read_count() == 1U + FRAME_COUNT + 1U);
    assert(fake_runtime_read_bytes() ==
           HEADER_BYTES + FRAME_COUNT * ENTRY_BYTES +
               WALLPAPER_ANIMATION_FRAME_BYTES);
    assert_frame_pattern(cover.pixels, 0U);
    wallpaper_animation_cover_release(&cover);
    assert(cover.pixels == NULL && cover.bytes == 0U);
    assert(fake_runtime_live_allocations() == 0U);

    fake_runtime_reset();
    make_package();
    s_package[PAYLOAD_OFFSET + 31U] ^= UINT8_C(0x01);
    assert(wallpaper_animation_cover_load(
               "wp_00000001.bin", &cover, NULL) == ESP_FAIL);
    assert(cover.pixels == NULL && cover.bytes == 0U);
    assert(fake_runtime_allocation_count() == 1U);
    assert(fake_runtime_live_allocations() == 0U);
}

static void test_initial_failures_keep_read_crc_and_format_distinct(void)
{
    wallpaper_animation_cover_t cover = {0};
    wallpaper_animation_player_t *player = NULL;
    wallpaper_animation_failure_t failure = WALLPAPER_ANIMATION_FAILURE_NONE;

    fake_runtime_reset();
    make_package();
    fake_runtime_animation_fail_reads(true);
    assert(wallpaper_animation_cover_load(
               "wp_00000001.bin", &cover, &failure) != ESP_OK);
    assert(failure == WALLPAPER_ANIMATION_FAILURE_READ);
    assert(cover.pixels == NULL && cover.bytes == 0U);

    fake_runtime_reset();
    make_package();
    s_package[4] = 1U;
    failure = WALLPAPER_ANIMATION_FAILURE_NONE;
    assert(wallpaper_animation_cover_load(
               "wp_00000001.bin", &cover, &failure) != ESP_OK);
    assert(failure == WALLPAPER_ANIMATION_FAILURE_FORMAT);

    fake_runtime_reset();
    make_package();
    s_package[PAYLOAD_OFFSET + 31U] ^= UINT8_C(0x01);
    failure = WALLPAPER_ANIMATION_FAILURE_NONE;
    assert(wallpaper_animation_cover_load(
               "wp_00000001.bin", &cover, &failure) != ESP_OK);
    assert(failure == WALLPAPER_ANIMATION_FAILURE_CRC);

    fake_runtime_reset();
    make_package();
    fake_runtime_animation_fail_reads(true);
    failure = WALLPAPER_ANIMATION_FAILURE_NONE;
    assert(wallpaper_animation_player_start(
               "wp_00000001.bin", 18U, &player, &failure) != ESP_OK);
    assert(player == NULL);
    assert(failure == WALLPAPER_ANIMATION_FAILURE_READ);

    fake_runtime_reset();
    make_package();
    s_package[4] = 1U;
    failure = WALLPAPER_ANIMATION_FAILURE_NONE;
    assert(wallpaper_animation_player_start(
               "wp_00000001.bin", 19U, &player, &failure) != ESP_OK);
    assert(player == NULL);
    assert(failure == WALLPAPER_ANIMATION_FAILURE_FORMAT);

    fake_runtime_reset();
    make_package();
    s_package[36U] ^= UINT8_C(0x01);
    failure = WALLPAPER_ANIMATION_FAILURE_NONE;
    assert(wallpaper_animation_player_start(
               "wp_00000001.bin", 20U, &player, &failure) != ESP_OK);
    assert(player == NULL);
    assert(failure == WALLPAPER_ANIMATION_FAILURE_CRC);
}

static void test_three_slots_prefetch_raw_frames_once_and_wrap(void)
{
    wallpaper_animation_player_t *player = start_player(77U);
    wallpaper_animation_player_frame_t first = {0};
    const size_t startup_reads = fake_runtime_read_count();
    const size_t startup_bytes = fake_runtime_read_bytes();

    fake_runtime_complete_decode();
    assert(fake_runtime_read_count() == startup_reads + 1U);
    assert(fake_runtime_read_bytes() ==
           startup_bytes + WALLPAPER_ANIMATION_FRAME_BYTES);
    assert(wallpaper_animation_player_poll(player, 0U, &first));
    assert(first.generation == 77U && first.sequence == 1U);
    assert(first.duration_ticks == 120U);
    assert_frame_pattern(first.pixels, 0U);
    const uint8_t *borrowed_pixels = first.pixels;

    fake_runtime_complete_decode();
    fake_runtime_complete_decode();
    assert(fake_runtime_read_count() == startup_reads + 3U);
    assert(fake_runtime_read_bytes() ==
           startup_bytes + 3U * WALLPAPER_ANIMATION_FRAME_BYTES);
    assert(first.pixels == borrowed_pixels);
    assert_frame_pattern(first.pixels, 0U);

    const size_t full_reads = fake_runtime_read_count();
    fake_runtime_complete_decode();
    assert(fake_runtime_read_count() == full_reads);
    assert(fake_runtime_live_allocations() == 3U);
    assert(fake_runtime_task_create_count() == 1U);
    assert(fake_runtime_task_delete_count() == 0U);
    assert(!wallpaper_animation_player_poll(player, UINT64_C(99999),
                                            &(wallpaper_animation_player_frame_t){0}));
    wallpaper_animation_player_release(player, first.slot, first.sequence);

    wallpaper_animation_player_frame_t second = {0};
    assert(wallpaper_animation_player_poll(player, UINT64_C(100000), &second));
    assert(second.sequence == 2U && second.duration_ticks == 240U);
    assert_frame_pattern(second.pixels, 1U);
    wallpaper_animation_player_release(player, second.slot, second.sequence);
    wallpaper_animation_player_frame_t wrapped = {0};
    assert(wallpaper_animation_player_poll(player, UINT64_C(300000), &wrapped));
    assert(wrapped.sequence == 3U && wrapped.duration_ticks == 120U);
    assert_frame_pattern(wrapped.pixels, 0U);
    wallpaper_animation_player_release(player, wrapped.slot, wrapped.sequence);
    stop_and_destroy(player, NULL);
}

static void test_absolute_deadline_late_drop_and_underrun_diagnostics(void)
{
    wallpaper_animation_player_t *player = start_player(8U);
    for (uint8_t index = 0U; index < 3U; ++index) {
        fake_runtime_complete_decode();
    }
    wallpaper_animation_player_frame_t frame = {0};
    assert(wallpaper_animation_player_poll(player, 0U, &frame));
    wallpaper_animation_player_release(player, frame.slot, frame.sequence);
    assert(wallpaper_animation_player_poll(player, UINT64_C(350000), &frame));
    assert(frame.sequence == 3U);
    wallpaper_animation_player_release(player, frame.slot, frame.sequence);
    assert(!wallpaper_animation_player_poll(player, UINT64_C(450000), &frame));
    wallpaper_animation_player_diagnostics_t diagnostics = {0};
    stop_and_destroy(player, &diagnostics);
    assert(diagnostics.late_frame_drops == 1U);
    assert(diagnostics.underruns == 1U);
}

static void request_stop_during_read(void *context)
{
    (void)context;
    wallpaper_animation_player_request_stop(s_hook_player);
}

static void destroy_during_read(void *context)
{
    (void)context;
    wallpaper_animation_player_destroy(s_hook_player);
    wallpaper_animation_player_destroy(s_hook_player);
    assert(fake_runtime_free_while_read_count() == 0U);
}

static void observe_worker_done_before_cleanup(void *context)
{
    wallpaper_animation_player_t *player = context;
    ++s_worker_done_observations;
    assert(!wallpaper_animation_player_take_stopped(player, NULL));
    assert(fake_runtime_live_allocations() == 3U);
    assert(fake_runtime_task_create_count() == 1U);
    assert(fake_runtime_task_delete_count() == 1U);
}

static void test_stop_during_read_fences_stale_frame(void)
{
    wallpaper_animation_player_diagnostics_t diagnostics = {0};
    s_hook_player = start_player(9U);
    fake_runtime_animation_set_read_hook(request_stop_during_read, NULL);
    fake_runtime_complete_decode();
    assert(wallpaper_animation_player_take_stopped(s_hook_player, &diagnostics));
    assert(diagnostics.stale_frames == 1U);
    assert(!wallpaper_animation_player_poll(
        s_hook_player, 0U, &(wallpaper_animation_player_frame_t){0}));
    assert(fake_runtime_live_allocations() == 0U);
    wallpaper_animation_player_destroy(s_hook_player);
    s_hook_player = NULL;
}

static void test_destroy_inside_active_read_defers_all_frees(void)
{
    s_hook_player = start_player(16U);
    s_worker_done_observations = 0U;
    fake_runtime_animation_set_worker_done_hook(
        observe_worker_done_before_cleanup, s_hook_player);
    fake_runtime_animation_set_read_hook(destroy_during_read, NULL);
    fake_runtime_complete_decode();
    assert(s_worker_done_observations == 1U);
    assert(fake_runtime_free_while_read_count() == 0U);
    assert(fake_runtime_live_allocations() == 0U);
    assert(fake_runtime_task_create_count() == 1U);
    assert(fake_runtime_task_delete_count() == 1U);
    s_hook_player = NULL;
}

static void test_take_stopped_waits_for_worker_cleanup_finalization(void)
{
    wallpaper_animation_player_t *player = start_player(17U);
    s_worker_done_observations = 0U;
    fake_runtime_animation_set_worker_done_hook(
        observe_worker_done_before_cleanup, player);
    wallpaper_animation_player_request_stop(player);
    assert(s_worker_done_observations == 1U);
    assert(wallpaper_animation_player_take_stopped(player, NULL));
    assert(fake_runtime_live_allocations() == 0U);
    assert(fake_runtime_task_create_count() ==
           fake_runtime_task_delete_count());
    wallpaper_animation_player_destroy(player);
}

static void test_read_and_crc_failures_never_publish_ready(void)
{
    wallpaper_animation_player_diagnostics_t diagnostics = {0};
    wallpaper_animation_player_t *player = start_player(10U);
    fake_runtime_animation_fail_reads(true);
    fake_runtime_complete_decode();
    assert(wallpaper_animation_player_take_stopped(player, &diagnostics));
    assert(diagnostics.read_failures == 1U);
    assert(!wallpaper_animation_player_poll(
        player, 0U, &(wallpaper_animation_player_frame_t){0}));
    wallpaper_animation_player_destroy(player);

    player = start_player(11U);
    s_package[PAYLOAD_OFFSET + 17U] ^= UINT8_C(0x80);
    fake_runtime_complete_decode();
    diagnostics = (wallpaper_animation_player_diagnostics_t){0};
    assert(wallpaper_animation_player_take_stopped(player, &diagnostics));
    assert(diagnostics.crc_failures == 1U);
    assert(!wallpaper_animation_player_poll(
        player, 0U, &(wallpaper_animation_player_frame_t){0}));
    wallpaper_animation_player_destroy(player);
}

static void test_start_cover_and_worker_allocation_failures_release_everything(void)
{
    for (size_t successful = 0U; successful < 3U; ++successful) {
        wallpaper_animation_player_t *player = NULL;
        fake_runtime_reset();
        make_package();
        fake_runtime_animation_fail_alloc_after(successful);
        assert(wallpaper_animation_player_start(
                   "wp_00000001.bin", 12U, &player, NULL) ==
               ESP_ERR_NO_MEM);
        assert(player == NULL && fake_runtime_live_allocations() == 0U);
    }

    wallpaper_animation_player_t *player = NULL;
    fake_runtime_reset();
    make_package();
    fake_runtime_animation_fail_task_create(true);
    assert(wallpaper_animation_player_start(
               "wp_00000001.bin", 13U, &player, NULL) == ESP_FAIL);
    assert(player == NULL && fake_runtime_live_allocations() == 0U);

    wallpaper_animation_cover_t cover = {0};
    fake_runtime_reset();
    make_package();
    fake_runtime_animation_fail_alloc_after(0U);
    assert(wallpaper_animation_cover_load(
               "wp_00000001.bin", &cover, NULL) == ESP_ERR_NO_MEM);
    assert(cover.pixels == NULL && cover.bytes == 0U);

    fake_runtime_reset();
    make_package();
    s_package[4] = 1U;
    assert(wallpaper_animation_player_start(
               "wp_00000001.bin", 14U, &player, NULL) == ESP_FAIL);
    assert(player == NULL && fake_runtime_allocation_count() == 0U);
}

static void test_destroy_defers_three_slots_until_borrow_release(void)
{
    wallpaper_animation_player_t *player = start_player(15U);
    fake_runtime_complete_decode();
    wallpaper_animation_player_frame_t frame = {0};
    assert(wallpaper_animation_player_poll(player, 0U, &frame));
    wallpaper_animation_player_request_stop(player);
    assert(wallpaper_animation_player_take_stopped(player, NULL));
    assert(fake_runtime_task_create_count() ==
           fake_runtime_task_delete_count());
    assert(fake_runtime_live_allocations() == 3U);
    wallpaper_animation_player_destroy(player);
    assert_frame_pattern(frame.pixels, 0U);
    wallpaper_animation_player_release(player, frame.slot, frame.sequence);
    assert(fake_runtime_live_allocations() == 0U);
}

int main(void)
{
    test_cover_is_one_aligned_raw_allocation_and_one_frame_read();
    test_initial_failures_keep_read_crc_and_format_distinct();
    test_three_slots_prefetch_raw_frames_once_and_wrap();
    test_absolute_deadline_late_drop_and_underrun_diagnostics();
    test_stop_during_read_fences_stale_frame();
    test_destroy_inside_active_read_defers_all_frees();
    test_take_stopped_waits_for_worker_cleanup_finalization();
    test_read_and_crc_failures_never_publish_ready();
    test_start_cover_and_worker_allocation_failures_release_everything();
    test_destroy_defers_three_slots_until_borrow_release();
    puts("WALLPAPER_ANIMATION_PLAYER_TESTS_OK cases=10");
    return 0;
}
