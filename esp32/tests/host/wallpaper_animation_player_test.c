#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif

#include "bsp_wallpaper_animation.h"
#include "bsp_wallpaper_animation_core.h"
#include "fake_runtime.h"

#define HEADER_BYTES 64U
#define DIRECTORY_BYTES 20U
#define PACKAGE_BYTES (2U * 1024U * 1024U)

static uint8_t s_package[PACKAGE_BYTES];
static uint8_t s_frame[BSP_WALLPAPER_RGB565_BYTES];
static bsp_wallpaper_animation_player_t *s_destroy_during_read_player;
static size_t s_worker_done_observations;

static void destroy_during_read(void *context)
{
    (void)context;
    bsp_wallpaper_animation_destroy(s_destroy_during_read_player);
    /* Repeated deferred destroy is idempotent until the worker exits. */
    bsp_wallpaper_animation_destroy(s_destroy_during_read_player);
    s_destroy_during_read_player = NULL;
}

static void observe_worker_done_before_cleanup(void *context)
{
    bsp_wallpaper_animation_player_t *player = context;
    ++s_worker_done_observations;
    assert(!bsp_wallpaper_animation_take_stopped(player, NULL));
    assert(fake_runtime_live_allocations() == 3U);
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
            crc = (crc >> 1U) ^ ((crc & 1U) ? UINT32_C(0xedb88320) : 0U);
        }
    }
    return ~crc;
}

static uint16_t tile_pixels(uint16_t index)
{
    return (uint16_t)((index % 30U == 29U ? 2U : 16U) *
                      (index / 30U == 29U ? 2U : 16U));
}

static void fill_frame_tile(uint8_t *frame, uint16_t tile, uint16_t pixel)
{
    const uint16_t tile_x = (uint16_t)((tile % 30U) * 16U);
    const uint16_t tile_y = (uint16_t)((tile / 30U) * 16U);
    const uint16_t width = tile_x == 464U ? 2U : 16U;
    const uint16_t height = tile_y == 464U ? 2U : 16U;
    for (uint16_t y = 0U; y < height; ++y) {
        for (uint16_t x = 0U; x < width; ++x) {
            put_u16(frame,
                    (uint32_t)((tile_y + y) * 466U + tile_x + x) * 2U,
                    pixel);
        }
    }
}

static uint32_t append_tile(uint32_t offset, uint16_t tile, uint16_t pixel)
{
    uint16_t remaining = tile_pixels(tile);
    const uint32_t encoded = offset + 8U;
    put_u16(s_package, offset, tile);
    s_package[offset + 2U] = 1U;
    put_u16(s_package, offset + 4U, remaining);
    offset = encoded;
    while (remaining != 0U) {
        const uint16_t run = remaining > 128U ? 128U : remaining;
        s_package[offset++] = (uint8_t)(0x80U | (run - 1U));
        put_u16(s_package, offset, pixel);
        offset += 2U;
        remaining = (uint16_t)(remaining - run);
    }
    put_u16(s_package, encoded - 2U, (uint16_t)(offset - encoded));
    return offset;
}

static void put_frame_tile_pixel(
    uint8_t *frame, uint16_t tile, uint16_t pixel_index, uint16_t pixel)
{
    const uint16_t tile_width = tile % 30U == 29U ? 2U : 16U;
    const uint32_t frame_pixel =
        ((uint32_t)(tile / 30U) * 16U + pixel_index / tile_width) * 466U +
        (uint32_t)(tile % 30U) * 16U + pixel_index % tile_width;
    put_u16(frame, frame_pixel * 2U, pixel);
}

static uint32_t append_literal_tile(
    uint32_t offset, uint16_t tile, uint16_t seed)
{
    const uint16_t pixels = tile_pixels(tile);
    const uint32_t encoded = offset + 8U;
    uint16_t produced = 0U;
    put_u16(s_package, offset, tile);
    s_package[offset + 2U] = 1U;
    put_u16(s_package, offset + 4U, pixels);
    offset = encoded;
    while (produced < pixels) {
        const uint16_t remaining = (uint16_t)(pixels - produced);
        const uint16_t cap = 128U;
        const uint16_t run = remaining > cap ? cap : remaining;
        s_package[offset++] = (uint8_t)(run - 1U);
        for (uint16_t index = 0U; index < run; ++index) {
            const uint16_t pixel =
                (uint16_t)(seed + produced + index);
            put_u16(s_package, offset, pixel);
            offset += 2U;
            put_frame_tile_pixel(
                s_frame, tile, (uint16_t)(produced + index), pixel);
        }
        produced = (uint16_t)(produced + run);
    }
    put_u16(s_package, encoded - 2U, (uint16_t)(offset - encoded));
    return offset;
}

static void make_package(void)
{
    static const uint16_t six_colors[] = {
        UINT16_C(0xf800), UINT16_C(0x07e0), UINT16_C(0x001f),
        UINT16_C(0xffff), UINT16_C(0x0000), UINT16_C(0x8410),
    };
    memset(s_package, 0, sizeof(s_package));
    uint32_t first = HEADER_BYTES + 2U * DIRECTORY_BYTES;
    for (uint16_t tile = 0U; tile < 900U; ++tile) {
        const uint16_t pixel = tile < 6U ? six_colors[tile] : UINT16_C(0x8410);
        first = append_tile(first, tile, pixel);
    }
    const uint32_t second = (first + 3U) & ~UINT32_C(3);
    const uint32_t end = append_tile(second, 0U, UINT16_C(0xabcd));
    memset(s_frame, 0, sizeof(s_frame));
    for (uint16_t tile = 0U; tile < 900U; ++tile) {
        const uint16_t pixel = tile < 6U ? six_colors[tile] : UINT16_C(0x8410);
        fill_frame_tile(s_frame, tile, pixel);
    }
    const uint32_t first_crc = crc32(s_frame, sizeof(s_frame));
    for (uint16_t y = 0U; y < 16U; ++y) {
        for (uint16_t x = 0U; x < 16U; ++x) {
            put_u16(s_frame, (uint32_t)(y * 466U + x) * 2U, UINT16_C(0xabcd));
        }
    }
    const uint32_t second_crc = crc32(s_frame, sizeof(s_frame));
    memcpy(s_package, "EEPA", 4U);
    s_package[4] = 1U;
    s_package[5] = 1U;
    s_package[6] = 16U;
    s_package[7] = 16U;
    put_u16(s_package, 8U, 466U);
    put_u16(s_package, 10U, 466U);
    put_u16(s_package, 12U, 2U);
    put_u16(s_package, 14U, DIRECTORY_BYTES);
    put_u32(s_package, 16U, 200U);
    put_u32(s_package, 20U, HEADER_BYTES);
    put_u32(s_package, 24U, HEADER_BYTES + 2U * DIRECTORY_BYTES);
    put_u32(s_package, 28U, end);
    put_u32(s_package, HEADER_BYTES, HEADER_BYTES + 2U * DIRECTORY_BYTES);
    put_u32(s_package, HEADER_BYTES + 4U, first - (HEADER_BYTES + 2U * DIRECTORY_BYTES));
    put_u16(s_package, HEADER_BYTES + 8U, 100U);
    put_u16(s_package, HEADER_BYTES + 10U, 1U);
    put_u16(s_package, HEADER_BYTES + 12U, 900U);
    put_u32(s_package, HEADER_BYTES + 16U, first_crc);
    put_u32(s_package, HEADER_BYTES + DIRECTORY_BYTES, second);
    put_u32(s_package, HEADER_BYTES + DIRECTORY_BYTES + 4U, end - second);
    put_u16(s_package, HEADER_BYTES + DIRECTORY_BYTES + 8U, 100U);
    put_u16(s_package, HEADER_BYTES + DIRECTORY_BYTES + 12U, 1U);
    put_u32(s_package, HEADER_BYTES + DIRECTORY_BYTES + 16U, second_crc);
    put_u32(s_package, 36U, crc32(s_package, 36U));
    fake_runtime_animation_set_blob(s_package, end);
}

static void make_frame_count_package(uint16_t frame_count)
{
    assert(frame_count >= 2U && frame_count <= 120U);
    const uint32_t payload_offset =
        HEADER_BYTES + (uint32_t)frame_count * DIRECTORY_BYTES;
    uint32_t record_offset = payload_offset;
    memset(s_package, 0, sizeof(s_package));
    for (uint32_t offset = 0U; offset < sizeof(s_frame); offset += 2U) {
        put_u16(s_frame, offset, UINT16_C(0x1234));
    }
    for (uint16_t tile = 0U; tile < 900U; ++tile) {
        record_offset = append_tile(
            record_offset, tile, UINT16_C(0x1234));
    }
    uint32_t directory = HEADER_BYTES;
    put_u32(s_package, directory, payload_offset);
    put_u32(s_package, directory + 4U, record_offset - payload_offset);
    put_u16(s_package, directory + 8U, 100U);
    put_u16(s_package, directory + 10U, 1U);
    put_u16(s_package, directory + 12U, 900U);
    put_u32(s_package, directory + 16U, crc32(s_frame, sizeof(s_frame)));

    for (uint16_t frame = 1U; frame < frame_count; ++frame) {
        const uint16_t pixel =
            (frame & 1U) != 0U ? UINT16_C(0xabcd) : UINT16_C(0x1234);
        const uint32_t next_record = (record_offset + 3U) & ~UINT32_C(3);
        record_offset = append_tile(next_record, 0U, pixel);
        for (uint16_t y = 0U; y < 16U; ++y) {
            for (uint16_t x = 0U; x < 16U; ++x) {
                put_u16(s_frame, (uint32_t)(y * 466U + x) * 2U, pixel);
            }
        }
        directory = HEADER_BYTES + (uint32_t)frame * DIRECTORY_BYTES;
        put_u32(s_package, directory, next_record);
        put_u32(s_package, directory + 4U, record_offset - next_record);
        put_u16(s_package, directory + 8U, 100U);
        put_u16(s_package, directory + 12U, 1U);
        put_u32(s_package, directory + 16U, crc32(s_frame, sizeof(s_frame)));
    }

    memcpy(s_package, "EEPA", 4U);
    s_package[4] = 1U;
    s_package[5] = 1U;
    s_package[6] = 16U;
    s_package[7] = 16U;
    put_u16(s_package, 8U, 466U);
    put_u16(s_package, 10U, 466U);
    put_u16(s_package, 12U, frame_count);
    put_u16(s_package, 14U, DIRECTORY_BYTES);
    put_u32(s_package, 16U, (uint32_t)frame_count * 100U);
    put_u32(s_package, 20U, HEADER_BYTES);
    put_u32(s_package, 24U, payload_offset);
    put_u32(s_package, 28U, record_offset);
    put_u32(s_package, 36U, crc32(s_package, 36U));
    fake_runtime_animation_set_blob(s_package, record_offset);
}

static void make_max_frame_package(void)
{
    make_frame_count_package(120U);
}

static void make_dense_max_frame_package(void)
{
    const uint16_t frame_count = 120U;
    const uint32_t payload_offset =
        HEADER_BYTES + (uint32_t)frame_count * DIRECTORY_BYTES;
    uint32_t record_offset = payload_offset;
    memset(s_package, 0, sizeof(s_package));
    for (uint16_t frame = 0U; frame < frame_count; ++frame) {
        const uint16_t pixel = (uint16_t)(UINT16_C(0x1200) + frame);
        const uint32_t frame_offset =
            (record_offset + 3U) & ~UINT32_C(3);
        record_offset = frame_offset;
        for (uint16_t tile = 0U; tile < 900U; ++tile) {
            record_offset = append_tile(record_offset, tile, pixel);
        }
        for (uint32_t offset = 0U; offset < sizeof(s_frame); offset += 2U) {
            put_u16(s_frame, offset, pixel);
        }
        const uint32_t directory =
            HEADER_BYTES + (uint32_t)frame * DIRECTORY_BYTES;
        put_u32(s_package, directory, frame_offset);
        put_u32(s_package, directory + 4U, record_offset - frame_offset);
        put_u16(s_package, directory + 8U, 100U);
        put_u16(s_package, directory + 10U, frame == 0U ? 1U : 0U);
        put_u16(s_package, directory + 12U, 900U);
        put_u32(s_package, directory + 16U, crc32(s_frame, sizeof(s_frame)));
    }
    memcpy(s_package, "EEPA", 4U);
    s_package[4] = 1U;
    s_package[5] = 1U;
    s_package[6] = 16U;
    s_package[7] = 16U;
    put_u16(s_package, 8U, 466U);
    put_u16(s_package, 10U, 466U);
    put_u16(s_package, 12U, frame_count);
    put_u16(s_package, 14U, DIRECTORY_BYTES);
    put_u32(s_package, 16U, 12000U);
    put_u32(s_package, 20U, HEADER_BYTES);
    put_u32(s_package, 24U, payload_offset);
    put_u32(s_package, 28U, record_offset);
    put_u32(s_package, 36U, crc32(s_package, 36U));
    assert(record_offset <= UINT32_C(5242880));
    fake_runtime_animation_set_blob(s_package, record_offset);
}

static void make_large_record_package_with_second_frame(
    uint16_t second_changed_tiles, uint16_t first_duration_ticks,
    uint16_t second_duration_ticks)
{
    const uint16_t frame_count = 2U;
    assert(second_changed_tiles >= 1U && second_changed_tiles <= 900U);
    assert(first_duration_ticks >= 100U && second_duration_ticks >= 100U);
    const uint32_t payload_offset =
        HEADER_BYTES + (uint32_t)frame_count * DIRECTORY_BYTES;
    uint32_t record_offset = payload_offset;
    memset(s_package, 0, sizeof(s_package));
    memset(s_frame, 0, sizeof(s_frame));
    for (uint16_t frame = 0U; frame < frame_count; ++frame) {
        const uint32_t frame_offset = (record_offset + 3U) & ~UINT32_C(3);
        record_offset = frame_offset;
        const uint16_t changed_tiles = frame == 0U
                                           ? 900U
                                           : second_changed_tiles;
        for (uint16_t tile = 0U; tile < changed_tiles; ++tile) {
            record_offset = append_literal_tile(
                record_offset, tile,
                (uint16_t)(UINT16_C(0x1000) + frame * 0x100U + tile));
        }
        const uint32_t directory =
            HEADER_BYTES + (uint32_t)frame * DIRECTORY_BYTES;
        put_u32(s_package, directory, frame_offset);
        put_u32(s_package, directory + 4U, record_offset - frame_offset);
        put_u16(s_package, directory + 8U,
                frame == 0U ? first_duration_ticks : second_duration_ticks);
        put_u16(s_package, directory + 10U, frame == 0U ? 1U : 0U);
        put_u16(s_package, directory + 12U, changed_tiles);
        put_u32(s_package, directory + 16U, crc32(s_frame, sizeof(s_frame)));
    }
    memcpy(s_package, "EEPA", 4U);
    s_package[4] = 1U;
    s_package[5] = 1U;
    s_package[6] = 16U;
    s_package[7] = 16U;
    put_u16(s_package, 8U, 466U);
    put_u16(s_package, 10U, 466U);
    put_u16(s_package, 12U, frame_count);
    put_u16(s_package, 14U, DIRECTORY_BYTES);
    put_u32(s_package, 16U,
            (uint32_t)first_duration_ticks + second_duration_ticks);
    put_u32(s_package, 20U, HEADER_BYTES);
    put_u32(s_package, 24U, payload_offset);
    put_u32(s_package, 28U, record_offset);
    put_u32(s_package, 36U, crc32(s_package, 36U));
    assert(record_offset < PACKAGE_BYTES);
    fake_runtime_animation_set_blob(s_package, record_offset);
}

static void make_large_record_package(void)
{
    make_large_record_package_with_second_frame(900U, 240U, 240U);
}

static void test_core_ownership_and_clock_regression(void)
{
    bsp_wallpaper_animation_core_t core;
    uint8_t slot;
    uint32_t sequence;
    uint16_t duration;
    bsp_wallpaper_animation_core_init(&core, 7U);
    assert(bsp_wallpaper_animation_core_reserve_decode(&core, &slot));
    assert(bsp_wallpaper_animation_core_publish(&core, slot, 100U, NULL));
    assert(bsp_wallpaper_animation_core_poll(&core, 0U, &slot, &sequence, &duration));
    assert(sequence == 1U && duration == 100U);
    bsp_wallpaper_animation_core_release(&core, slot, sequence + 1U);
    assert(core.slots[slot].state == BSP_WALLPAPER_ANIMATION_SLOT_DISPLAY);
    bsp_wallpaper_animation_core_release(&core, slot, sequence);
    assert(bsp_wallpaper_animation_core_reserve_decode(&core, &slot));
    assert(bsp_wallpaper_animation_core_publish(&core, slot, 100U, NULL));
    assert(!bsp_wallpaper_animation_core_poll(&core, 1U, &slot, &sequence, &duration));
    assert(!bsp_wallpaper_animation_core_poll(&core, 0U, &slot, &sequence, &duration));
    assert(bsp_wallpaper_animation_core_poll(&core, 83334U, &slot, &sequence, &duration));
    const uint32_t reused_sequence = sequence;
    bsp_wallpaper_animation_core_release(&core, slot, 1U);
    assert(core.slots[slot].state == BSP_WALLPAPER_ANIMATION_SLOT_DISPLAY);
    bsp_wallpaper_animation_core_release(&core, slot, reused_sequence);

    bsp_wallpaper_animation_core_init(&core, 7U);
    uint64_t now = 0U;
    for (uint32_t frame = 0U; frame < 1200U; ++frame) {
        assert(bsp_wallpaper_animation_core_reserve_decode(&core, &slot));
        assert(bsp_wallpaper_animation_core_publish(&core, slot, 101U, NULL));
        assert(bsp_wallpaper_animation_core_poll(&core, now, &slot, &sequence, &duration));
        bsp_wallpaper_animation_core_release(&core, slot, sequence);
        now = core.deadline_us;
    }
    assert(now == UINT64_C(101000000));
}

static void test_core_uses_absolute_240_tick_timeline(void)
{
    bsp_wallpaper_animation_core_t core;
    uint8_t slot;
    uint32_t sequence;
    uint16_t duration;
    bsp_wallpaper_animation_core_init(&core, 9U);

    for (uint32_t frame = 0U; frame < 10U; ++frame) {
        assert(bsp_wallpaper_animation_core_reserve_decode(&core, &slot));
        assert(bsp_wallpaper_animation_core_publish(&core, slot, 240U, NULL));
        const uint64_t actual = frame == 1U ? UINT64_C(250000)
                                           : (frame == 0U ? 0U : core.deadline_us);
        assert(bsp_wallpaper_animation_core_poll(
            &core, actual, &slot, &sequence, &duration));
        assert(duration == 240U);
        assert(core.deadline_us == (uint64_t)(frame + 1U) * UINT64_C(200000));
        bsp_wallpaper_animation_core_release(&core, slot, sequence);
    }
    assert(core.deadline_us == UINT64_C(2000000));
}

static void test_core_drops_stale_ready_frames_and_reanchors(void)
{
    bsp_wallpaper_animation_core_t core;
    uint8_t slots[3];
    uint8_t presented;
    uint32_t sequence;
    uint16_t duration;
    bsp_wallpaper_animation_core_init(&core, 11U);
    for (uint8_t index = 0U; index < 3U; ++index) {
        assert(bsp_wallpaper_animation_core_reserve_decode(
            &core, &slots[index]));
        assert(bsp_wallpaper_animation_core_publish(
            &core, slots[index], 240U, NULL));
    }
    assert(bsp_wallpaper_animation_core_poll(
        &core, 0U, &presented, &sequence, &duration));
    assert(sequence == 1U);
    bsp_wallpaper_animation_core_release(&core, presented, sequence);

    assert(bsp_wallpaper_animation_core_poll(
        &core, UINT64_C(650000), &presented, &sequence, &duration));
    assert(sequence == 3U);
    assert(core.last_dropped_ready_frames == 1U);
    assert(core.total_dropped_ready_frames == 1U);
    assert(core.last_reanchored);
    assert(core.deadline_us == UINT64_C(850000));
    bsp_wallpaper_animation_core_release(&core, presented, sequence);

    assert(bsp_wallpaper_animation_core_reserve_decode(&core, &presented));
    assert(bsp_wallpaper_animation_core_publish(
        &core, presented, 240U, NULL));
    assert(bsp_wallpaper_animation_core_poll(
        &core, UINT64_C(850000), &presented, &sequence, &duration));
    assert(!core.last_reanchored);
    assert(core.last_dropped_ready_frames == 0U);
    assert(core.deadline_us == UINT64_C(1050000));
}

static void test_rgb565_le_contract_is_shared_by_static_and_animation(void)
{
    static const uint8_t expected_le[] = {
        0x00U, 0xf8U, 0xe0U, 0x07U, 0x1fU, 0x00U,
        0xffU, 0xffU, 0x00U, 0x00U, 0x10U, 0x84U,
    };
    static const uint16_t expected_pixels[] = {
        UINT16_C(0xf800), UINT16_C(0x07e0), UINT16_C(0x001f),
        UINT16_C(0xffff), UINT16_C(0x0000), UINT16_C(0x8410),
    };
    lv_image_dsc_t static_descriptor;
    bsp_wallpaper_animation_player_t *player = NULL;
    bsp_wallpaper_animation_frame_t frame;

    bsp_wallpaper_image_init_rgb565_descriptor(
        &static_descriptor, expected_le);
    assert(static_descriptor.data == expected_le);
    assert(memcmp(static_descriptor.data, expected_le, sizeof(expected_le)) == 0);

    fake_runtime_reset();
    make_package();
    assert(bsp_wallpaper_animation_start(
               "wp_00000001.bin", 10U, &player) == ESP_OK);
    fake_runtime_complete_decode();
    assert(bsp_wallpaper_animation_poll_frame(player, 0U, &frame));
    assert(frame.descriptor->data != NULL);
    const uint8_t *animation_pixels = frame.descriptor->data;
    for (uint16_t tile = 0U; tile < 6U; ++tile) {
        const uint32_t offset = (uint32_t)(tile * 16U) * 2U;
        assert(animation_pixels[offset] == (uint8_t)expected_pixels[tile]);
        assert(animation_pixels[offset + 1U] ==
               (uint8_t)(expected_pixels[tile] >> 8U));
    }
    bsp_wallpaper_animation_release_frame(player, frame.slot, frame.sequence);
    bsp_wallpaper_animation_request_stop(player);
    bsp_wallpaper_animation_destroy(player);
}

static void test_player_decode_release_loop_and_stop(void)
{
    bsp_wallpaper_animation_player_t *player = NULL;
    bsp_wallpaper_animation_frame_t frame;
    fake_runtime_reset();
    make_package();
    assert(bsp_wallpaper_animation_start("wp_00000001.bin", 7U, &player) == ESP_OK);
    assert(fake_runtime_live_allocations() == 3U);
    assert(!bsp_wallpaper_animation_poll_frame(player, 0U, &frame));
    fake_runtime_complete_decode();
    assert(bsp_wallpaper_animation_poll_frame(player, 0U, &frame));
    assert(frame.generation == 7U && frame.sequence == 1U);
    bsp_wallpaper_animation_release_frame(player, frame.slot, frame.sequence);
    fake_runtime_complete_decode();
    assert(!bsp_wallpaper_animation_poll_frame(player, 83332U, &frame));
    assert(bsp_wallpaper_animation_poll_frame(player, 83333U, &frame));
    assert(frame.sequence == 2U);
    bsp_wallpaper_animation_release_frame(player, frame.slot, frame.sequence);
    bsp_wallpaper_animation_request_stop(player);
    assert(fake_runtime_live_allocations() == 0U);
    assert(fake_runtime_task_create_count() == fake_runtime_task_delete_count());
    bsp_wallpaper_animation_destroy(player);
}

static void test_underrun_holds_last_frame_without_catch_up(void)
{
    bsp_wallpaper_animation_player_t *player = NULL;
    bsp_wallpaper_animation_frame_t frame;
    fake_runtime_reset();
    make_package();
    assert(bsp_wallpaper_animation_start("wp_00000001.bin", 8U, &player) == ESP_OK);
    fake_runtime_complete_decode();
    assert(bsp_wallpaper_animation_poll_frame(player, 0U, &frame));
    const lv_image_dsc_t *last = frame.descriptor;
    bsp_wallpaper_animation_release_frame(player, frame.slot, frame.sequence);
    assert(!bsp_wallpaper_animation_poll_frame(player, 100000U, &frame));
    assert(frame.descriptor == last);
    fake_runtime_complete_decode();
    assert(bsp_wallpaper_animation_poll_frame(player, 100000U, &frame));
    assert(!bsp_wallpaper_animation_poll_frame(player, 100000U, &frame));
    bsp_wallpaper_animation_release_frame(player, frame.slot, frame.sequence);
    bsp_wallpaper_animation_request_stop(player);
    bsp_wallpaper_animation_destroy(player);
}

static void test_max_frame_sequential_playback_has_bounded_reads(void)
{
    bsp_wallpaper_animation_player_t *player = NULL;
    bsp_wallpaper_animation_frame_t frame;
    fake_runtime_reset();
    make_max_frame_package();
    assert(bsp_wallpaper_animation_start(
               "wp_00000001.bin", 11U, &player) == ESP_OK);
    const size_t startup_reads = fake_runtime_read_count();
    assert(startup_reads <= 1400U);
    uint64_t now_us = 0U;
    for (uint16_t index = 0U; index < 120U; ++index) {
        fake_runtime_complete_decode();
        assert(bsp_wallpaper_animation_poll_frame(player, now_us, &frame));
        bsp_wallpaper_animation_release_frame(
            player, frame.slot, frame.sequence);
        now_us += UINT64_C(100000);
    }
    const size_t total_reads = fake_runtime_read_count();
    fprintf(stderr,
            "max_frame_reads startup=%zu sequential=%zu\n",
            startup_reads, total_reads);
    assert(total_reads <= 4000U);
    bsp_wallpaper_animation_request_stop(player);
    bsp_wallpaper_animation_destroy(player);
}

static void test_every_supported_frame_count_starts_without_sample_constants(void)
{
    for (uint16_t frame_count = 2U; frame_count <= 120U; ++frame_count) {
        bsp_wallpaper_animation_player_t *player = NULL;
        fake_runtime_reset();
        make_frame_count_package(frame_count);
        assert(bsp_wallpaper_animation_start(
                   "wp_00000001.bin", (uint32_t)frame_count + 1000U,
                   &player) == ESP_OK);
        bsp_wallpaper_animation_request_stop(player);
        bsp_wallpaper_animation_destroy(player);
        assert(fake_runtime_live_allocations() == 0U);
        assert(fake_runtime_animation_record_live_allocations() == 0U);
    }
}

static void test_player_owns_canonical_blob_key(void)
{
    bsp_wallpaper_animation_player_t *player = NULL;
    bsp_wallpaper_animation_frame_t frame;
    char caller_key[16] = "wp_00000001.bin";
    fake_runtime_reset();
    make_package();
    fake_runtime_animation_expect_key(caller_key);
    assert(bsp_wallpaper_animation_start(caller_key, 12U, &player) == ESP_OK);
    memset(caller_key, 'x', sizeof(caller_key) - 1U);
    caller_key[sizeof(caller_key) - 1U] = '\0';
    fake_runtime_complete_decode();
    assert(fake_runtime_keyed_read_count() != 0U);
    assert(fake_runtime_wrong_key_read_count() == 0U);
    assert(bsp_wallpaper_animation_poll_frame(player, 0U, &frame));
    bsp_wallpaper_animation_release_frame(player, frame.slot, frame.sequence);
    bsp_wallpaper_animation_request_stop(player);
    bsp_wallpaper_animation_destroy(player);

    char unterminated[16];
    memcpy(unterminated, "wp_00000001.bin", 15U);
    unterminated[15] = 'x';
    assert(bsp_wallpaper_animation_start(
               unterminated, 13U, &player) == ESP_ERR_INVALID_ARG);
}

static void test_dense_max_package_has_bounded_storage_io(void)
{
    bsp_wallpaper_image_t cover = {0};
    bsp_wallpaper_animation_player_t *player = NULL;
    bsp_wallpaper_animation_frame_t frame;
    fake_runtime_reset();
    make_dense_max_frame_package();
    const size_t package_bytes = fake_runtime_animation_length();
    assert(bsp_wallpaper_animation_cover_load(
               "wp_00000001.bin", &cover) == ESP_OK);
    const size_t cover_reads = fake_runtime_read_count();
    const size_t cover_bytes = fake_runtime_read_bytes();
    fprintf(stderr, "dense_io cover_calls=%zu cover_bytes=%zu\n",
            cover_reads, cover_bytes);
    assert(cover_reads <= 1U);
    assert(cover_bytes <= 65536U);
    bsp_wallpaper_image_release(&cover);

    const size_t before_start_calls = fake_runtime_read_count();
    const size_t before_start_bytes = fake_runtime_read_bytes();
    assert(bsp_wallpaper_animation_start(
               "wp_00000001.bin", 15U, &player) == ESP_OK);
    const size_t startup_calls =
        fake_runtime_read_count() - before_start_calls;
    const size_t startup_bytes =
        fake_runtime_read_bytes() - before_start_bytes;
    fprintf(stderr,
            "dense_io startup_calls=%zu startup_bytes=%zu package=%zu\n",
            startup_calls, startup_bytes, package_bytes);
    assert(startup_calls <= 1U);
    assert(startup_bytes <= 65536U);
    const size_t before_loop_calls = fake_runtime_read_count();
    const size_t before_loop_bytes = fake_runtime_read_bytes();
    uint64_t now_us = 0U;
    for (uint16_t index = 0U; index < 120U; ++index) {
        fake_runtime_complete_decode();
        assert(bsp_wallpaper_animation_poll_frame(player, now_us, &frame));
        bsp_wallpaper_animation_release_frame(
            player, frame.slot, frame.sequence);
        now_us += UINT64_C(100000);
    }
    const size_t loop_calls =
        fake_runtime_read_count() - before_loop_calls;
    const size_t loop_bytes =
        fake_runtime_read_bytes() - before_loop_bytes;
    fprintf(stderr,
            "dense_io startup_calls=%zu startup_bytes=%zu "
            "loop_calls=%zu loop_bytes=%zu package=%zu\n",
            startup_calls, startup_bytes, loop_calls, loop_bytes,
            package_bytes);
    /* The generic record path performs exactly one bounded sequential fill
     * per frame while progressively warming the optional package cache. */
    assert(loop_calls == 120U);
    assert(loop_bytes <= package_bytes + 65536U);
    bsp_wallpaper_animation_request_stop(player);
    bsp_wallpaper_animation_destroy(player);
}

static void test_large_frame_record_is_prefetched_in_one_storage_read(void)
{
    bsp_wallpaper_animation_player_t *player = NULL;
    bsp_wallpaper_animation_frame_t frame;
    fake_runtime_reset();
    make_large_record_package();
    assert(bsp_wallpaper_animation_start(
               "wp_00000001.bin", 17U, &player) == ESP_OK);
    const size_t before_first = fake_runtime_read_count();
    fake_runtime_complete_decode();
    assert(fake_runtime_read_count() - before_first == 1U);
    assert(bsp_wallpaper_animation_poll_frame(player, 0U, &frame));
    bsp_wallpaper_animation_release_frame(player, frame.slot, frame.sequence);

    const size_t before_second = fake_runtime_read_count();
    fake_runtime_complete_decode();
    assert(fake_runtime_read_count() - before_second == 1U);
    assert(bsp_wallpaper_animation_poll_frame(
        player, UINT64_C(200000), &frame));
    bsp_wallpaper_animation_release_frame(player, frame.slot, frame.sequence);
    bsp_wallpaper_animation_request_stop(player);
    bsp_wallpaper_animation_destroy(player);
}

static void test_package_cache_warms_once_then_eliminates_storage_reads(void)
{
    bsp_wallpaper_animation_player_t *player = NULL;
    bsp_wallpaper_animation_frame_t frame;
    fake_runtime_reset();
    make_large_record_package();
    assert(bsp_wallpaper_animation_start(
               "wp_00000001.bin", 18U, &player) == ESP_OK);
    const size_t before = fake_runtime_read_count();
    for (uint16_t index = 0U; index < 2U; ++index) {
        fake_runtime_complete_decode();
        assert(bsp_wallpaper_animation_poll_frame(
            player, (uint64_t)index * UINT64_C(200000), &frame));
        bsp_wallpaper_animation_release_frame(
            player, frame.slot, frame.sequence);
    }
    const size_t warmed = fake_runtime_read_count();
    assert(warmed - before == 2U);
    for (uint16_t index = 2U; index < 6U; ++index) {
        fake_runtime_complete_decode();
        assert(bsp_wallpaper_animation_poll_frame(
            player, (uint64_t)index * UINT64_C(200000), &frame));
        bsp_wallpaper_animation_release_frame(
            player, frame.slot, frame.sequence);
    }
    assert(fake_runtime_read_count() == warmed);
    bsp_wallpaper_animation_request_stop(player);
    bsp_wallpaper_animation_destroy(player);
}

static void test_package_cache_gate_falls_back_to_bounded_record_reads(void)
{
    bsp_wallpaper_animation_player_t *player = NULL;
    bsp_wallpaper_animation_frame_t frame;
    fake_runtime_reset();
    fake_runtime_animation_set_package_cache_allowed(false);
    make_large_record_package();
    assert(bsp_wallpaper_animation_start(
               "wp_00000001.bin", 19U, &player) == ESP_OK);
    const size_t before = fake_runtime_read_count();
    for (uint16_t index = 0U; index < 6U; ++index) {
        fake_runtime_complete_decode();
        assert(bsp_wallpaper_animation_poll_frame(
            player, (uint64_t)index * UINT64_C(200000), &frame));
        bsp_wallpaper_animation_release_frame(
            player, frame.slot, frame.sequence);
    }
    assert(fake_runtime_read_count() - before == 6U);
    bsp_wallpaper_animation_request_stop(player);
    bsp_wallpaper_animation_destroy(player);
    assert(fake_runtime_live_allocations() == 0U);
}

static void test_mixed_dense_sparse_records_keep_prefetch_contract_and_timing(void)
{
    bsp_wallpaper_animation_player_t *player = NULL;
    bsp_wallpaper_animation_frame_t frame;
    fake_runtime_reset();
    fake_runtime_animation_set_package_cache_allowed(false);
    make_large_record_package_with_second_frame(1U, 120U, 137U);
    assert(bsp_wallpaper_animation_start(
               "wp_00000001.bin", 73U, &player) == ESP_OK);
    assert(fake_runtime_animation_record_live_allocations() == 2U);

    size_t before = fake_runtime_read_count();
    fake_runtime_complete_decode();
    assert(fake_runtime_read_count() - before == 1U);
    assert(bsp_wallpaper_animation_poll_frame(player, 0U, &frame));
    assert(frame.generation == 73U && frame.sequence == 1U);
    assert(frame.duration_ticks == 120U);
    bsp_wallpaper_animation_release_frame(player, frame.slot, frame.sequence);

    before = fake_runtime_read_count();
    fake_runtime_complete_decode();
    assert(fake_runtime_read_count() - before == 1U);
    assert(bsp_wallpaper_animation_poll_frame(
        player, UINT64_C(100000), &frame));
    assert(frame.sequence == 2U && frame.duration_ticks == 137U);
    bsp_wallpaper_animation_release_frame(player, frame.slot, frame.sequence);

    before = fake_runtime_read_count();
    fake_runtime_complete_decode();
    assert(fake_runtime_read_count() - before == 1U);
    assert(bsp_wallpaper_animation_poll_frame(
        player, UINT64_C(214166), &frame));
    assert(frame.sequence == 3U && frame.duration_ticks == 120U);
    bsp_wallpaper_animation_release_frame(player, frame.slot, frame.sequence);

    bsp_wallpaper_animation_request_stop(player);
    bsp_wallpaper_animation_destroy(player);
    assert(fake_runtime_live_allocations() == 0U);
    assert(fake_runtime_animation_record_live_allocations() == 0U);
}

static void test_record_buffer_allocation_failures_fall_back_without_oom(void)
{
    for (size_t failed_record = 0U; failed_record < 2U; ++failed_record) {
        bsp_wallpaper_animation_player_t *player = NULL;
        bsp_wallpaper_animation_frame_t frame;
        fake_runtime_reset();
        fake_runtime_animation_set_package_cache_allowed(false);
        fake_runtime_animation_fail_record_alloc_once_at(failed_record);
        make_large_record_package();
        assert(bsp_wallpaper_animation_start(
                   "wp_00000001.bin", (uint32_t)(80U + failed_record),
                   &player) == ESP_OK);
        fake_runtime_complete_decode();
        assert(bsp_wallpaper_animation_poll_frame(player, 0U, &frame));
        bsp_wallpaper_animation_release_frame(
            player, frame.slot, frame.sequence);
        bsp_wallpaper_animation_request_stop(player);
        bsp_wallpaper_animation_destroy(player);
        assert(fake_runtime_live_allocations() == 0U);
        assert(fake_runtime_animation_record_live_allocations() == 0U);
    }
}

static void test_player_does_not_read_past_exact_16_byte_key(void)
{
#ifdef _WIN32
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    const size_t page = info.dwPageSize;
    uint8_t *pages = VirtualAlloc(
        NULL, page * 2U, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    assert(pages != NULL);
    DWORD old_protect = 0U;
    assert(VirtualProtect(
        pages + page, page, PAGE_NOACCESS, &old_protect));
    char *caller_key = (char *)(pages + page - 16U);
    memcpy(caller_key, "wp_00000001.bin", 16U);
    bsp_wallpaper_animation_player_t *player = NULL;
    fake_runtime_reset();
    make_package();
    fake_runtime_animation_expect_key(caller_key);
    assert(bsp_wallpaper_animation_start(
               caller_key, 14U, &player) == ESP_OK);
    bsp_wallpaper_animation_request_stop(player);
    bsp_wallpaper_animation_destroy(player);
    assert(VirtualFree(pages, 0U, MEM_RELEASE));
#endif
}

static void test_failures_and_cover_ownership(void)
{
    bsp_wallpaper_animation_player_t *player = NULL;
    bsp_wallpaper_image_t cover = {0};
    for (size_t fail = 0U; fail < 3U; ++fail) {
        fake_runtime_reset();
        make_package();
        fake_runtime_animation_fail_alloc_after(fail);
        assert(bsp_wallpaper_animation_start("wp_00000001.bin", 3U, &player) == ESP_ERR_NO_MEM);
        assert(player == NULL && fake_runtime_live_allocations() == 0U);
    }
    fake_runtime_reset();
    make_package();
    fake_runtime_animation_fail_task_create(true);
    assert(bsp_wallpaper_animation_start("wp_00000001.bin", 3U, &player) == ESP_FAIL);
    assert(player == NULL && fake_runtime_live_allocations() == 0U);
    fake_runtime_reset();
    make_package();
    assert(bsp_wallpaper_animation_cover_load("wp_00000001.bin", &cover) == ESP_OK);
    assert(bsp_wallpaper_image_is_loaded(&cover));
    bsp_wallpaper_image_release(&cover);
    assert(fake_runtime_live_allocations() == 0U);

    fake_runtime_reset();
    make_package();
    assert(bsp_wallpaper_animation_start("wp_00000001.bin", 4U, &player) == ESP_OK);
    fake_runtime_animation_fail_reads(true);
    fake_runtime_complete_decode();
    bsp_wallpaper_animation_diagnostics_t diagnostics = {0};
    assert(bsp_wallpaper_animation_take_stopped(player, &diagnostics));
    assert(diagnostics.read_failures == 1U);
    assert(fake_runtime_live_allocations() == 0U);
    bsp_wallpaper_animation_destroy(player);

    fake_runtime_reset();
    make_package();
    assert(bsp_wallpaper_animation_start("wp_00000001.bin", 5U, &player) == ESP_OK);
    s_package[HEADER_BYTES + 2U * DIRECTORY_BYTES + 9U] ^= 1U;
    fake_runtime_complete_decode();
    diagnostics = (bsp_wallpaper_animation_diagnostics_t){0};
    assert(bsp_wallpaper_animation_take_stopped(player, &diagnostics));
    assert(diagnostics.crc_failures == 1U);
    assert(fake_runtime_live_allocations() == 0U);
    bsp_wallpaper_animation_destroy(player);

    fake_runtime_reset();
    make_package();
    assert(bsp_wallpaper_animation_start(
               "wp_00000001.bin", 6U, &player) == ESP_OK);
    s_package[HEADER_BYTES + 2U * DIRECTORY_BYTES + 2U] = 2U;
    fake_runtime_complete_decode();
    diagnostics = (bsp_wallpaper_animation_diagnostics_t){0};
    assert(bsp_wallpaper_animation_take_stopped(player, &diagnostics));
    assert(diagnostics.decode_failures == 1U);
    assert(fake_runtime_live_allocations() == 0U);
    bsp_wallpaper_animation_destroy(player);
}

static void test_destroy_defers_release_until_active_read_returns(void)
{
    fake_runtime_reset();
    make_package();
    assert(bsp_wallpaper_animation_start("wp_00000001.bin", 9U,
                                         &s_destroy_during_read_player) == ESP_OK);
    fake_runtime_animation_set_read_hook(destroy_during_read, NULL);
    fake_runtime_complete_decode();
    assert(fake_runtime_free_while_read_count() == 0U);
    assert(fake_runtime_live_allocations() == 0U);
    assert(fake_runtime_task_create_count() == fake_runtime_task_delete_count());
}

static void test_destroy_preserves_outstanding_display_until_matching_release(void)
{
    bsp_wallpaper_animation_player_t *player = NULL;
    bsp_wallpaper_animation_frame_t frame;
    fake_runtime_reset();
    make_package();
    assert(bsp_wallpaper_animation_start("wp_00000001.bin", 10U, &player) == ESP_OK);
    fake_runtime_complete_decode();
    assert(bsp_wallpaper_animation_poll_frame(player, 0U, &frame));
    bsp_wallpaper_animation_request_stop(player);
    assert(bsp_wallpaper_animation_take_stopped(player, NULL));
    bsp_wallpaper_animation_destroy(player);
    assert(fake_runtime_live_allocations() == 3U);
    assert(frame.descriptor->reserved == 1U);
    bsp_wallpaper_animation_release_frame(player, frame.slot, frame.sequence);
    assert(fake_runtime_live_allocations() == 0U);
}

static void test_take_stopped_waits_for_worker_cleanup(void)
{
    bsp_wallpaper_animation_player_t *player = NULL;
    fake_runtime_reset();
    make_package();
    s_worker_done_observations = 0U;
    assert(bsp_wallpaper_animation_start(
               "wp_00000001.bin", 16U, &player) == ESP_OK);
    fake_runtime_animation_fail_reads(true);
    fake_runtime_animation_set_worker_done_hook(
        observe_worker_done_before_cleanup, player);
    fake_runtime_complete_decode();
    assert(s_worker_done_observations == 1U);
    assert(bsp_wallpaper_animation_take_stopped(player, NULL));
    assert(fake_runtime_live_allocations() == 0U);
    assert(fake_runtime_free_count() == 3U);
    bsp_wallpaper_animation_destroy(player);
    assert(fake_runtime_free_count() == 3U);
}

int main(void)
{
    test_core_ownership_and_clock_regression();
    test_core_uses_absolute_240_tick_timeline();
    test_core_drops_stale_ready_frames_and_reanchors();
    test_rgb565_le_contract_is_shared_by_static_and_animation();
    test_player_decode_release_loop_and_stop();
    test_underrun_holds_last_frame_without_catch_up();
    test_player_owns_canonical_blob_key();
    test_dense_max_package_has_bounded_storage_io();
    test_large_frame_record_is_prefetched_in_one_storage_read();
    test_package_cache_warms_once_then_eliminates_storage_reads();
    test_package_cache_gate_falls_back_to_bounded_record_reads();
    test_mixed_dense_sparse_records_keep_prefetch_contract_and_timing();
    test_record_buffer_allocation_failures_fall_back_without_oom();
    test_player_does_not_read_past_exact_16_byte_key();
    test_max_frame_sequential_playback_has_bounded_reads();
    test_every_supported_frame_count_starts_without_sample_constants();
    test_failures_and_cover_ownership();
    test_destroy_defers_release_until_active_read_returns();
    test_destroy_preserves_outstanding_display_until_matching_release();
    test_take_stopped_waits_for_worker_cleanup();
    puts("WALLPAPER_ANIMATION_PLAYER_TESTS_OK");
    return 0;
}
