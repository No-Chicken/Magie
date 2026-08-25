#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "eebadge/wallpaper_animation.h"

#define PACKAGE_CAPACITY UINT32_C(65536)
#define HEADER_BYTES 64U
#define DIRECTORY_BYTES 20U
#define TILE_RECORD_HEADER_BYTES 8U

typedef struct {
    uint8_t bytes[PACKAGE_CAPACITY];
    uint32_t length;
} package_builder_t;

typedef struct {
    const uint8_t *bytes;
    uint32_t length;
} memory_source_t;

static size_t memory_read_at(void *ctx, uint32_t offset, uint8_t *bytes,
                             size_t length)
{
    const memory_source_t *memory = ctx;
    if (offset > memory->length || length > memory->length - offset) {
        return 0U;
    }
    memcpy(bytes, memory->bytes + offset, length);
    return length;
}

static wallpaper_animation_source_t memory_source(const uint8_t *bytes,
                                                  uint32_t length)
{
    static memory_source_t memory;
    memory.bytes = bytes;
    memory.length = length;
    return (wallpaper_animation_source_t){
        .read_at = memory_read_at,
        .ctx = &memory,
        .length = length,
    };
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

static uint32_t get_u32(const uint8_t *bytes, uint32_t offset)
{
    return (uint32_t)bytes[offset] |
           ((uint32_t)bytes[offset + 1U] << 8U) |
           ((uint32_t)bytes[offset + 2U] << 16U) |
           ((uint32_t)bytes[offset + 3U] << 24U);
}

static uint16_t tile_pixels(uint16_t tile_index)
{
    const uint16_t x = (uint16_t)(tile_index % 30U);
    const uint16_t y = (uint16_t)(tile_index / 30U);
    const uint16_t width = x == 29U ? 2U : 16U;
    const uint16_t height = y == 29U ? 2U : 16U;
    return (uint16_t)(width * height);
}

static uint32_t append_repeat_tile(package_builder_t *builder,
                                   uint32_t offset, uint16_t tile_index,
                                   uint16_t pixel)
{
    const uint16_t pixels = tile_pixels(tile_index);
    uint16_t remaining = pixels;
    uint32_t encoded_offset;
    put_u16(builder->bytes, offset, tile_index);
    builder->bytes[offset + 2U] = 1U;
    builder->bytes[offset + 3U] = 0U;
    put_u16(builder->bytes, offset + 4U, pixels);
    encoded_offset = offset + TILE_RECORD_HEADER_BYTES;
    while (remaining != 0U) {
        const uint16_t run = remaining > 128U ? 128U : remaining;
        builder->bytes[encoded_offset++] =
            (uint8_t)(UINT8_C(0x80) | (run - 1U));
        put_u16(builder->bytes, encoded_offset, pixel);
        encoded_offset += 2U;
        remaining = (uint16_t)(remaining - run);
    }
    put_u16(builder->bytes, offset + 6U,
            (uint16_t)(encoded_offset - offset - TILE_RECORD_HEADER_BYTES));
    return encoded_offset;
}

static void fill_frame(uint8_t *frame, uint16_t pixel)
{
    for (uint32_t offset = 0U; offset < WALLPAPER_ANIMATION_FRAME_BYTES;
         offset += 2U) {
        put_u16(frame, offset, pixel);
    }
}

static void apply_tile_zero(uint8_t *frame, uint16_t pixel)
{
    for (uint16_t y = 0U; y < 16U; ++y) {
        for (uint16_t x = 0U; x < 16U; ++x) {
            put_u16(frame, (uint32_t)(y * 466U + x) * 2U, pixel);
        }
    }
}

static void refresh_header_crc(package_builder_t *builder)
{
    put_u32(builder->bytes, 36U, crc32(builder->bytes, 36U));
}

static void build_package(package_builder_t *builder)
{
    uint8_t frame[WALLPAPER_ANIMATION_FRAME_BYTES];
    memset(builder, 0, sizeof(*builder));
    const uint32_t payload_offset = HEADER_BYTES + 2U * DIRECTORY_BYTES;
    uint32_t record_zero = payload_offset;
    for (uint16_t tile = 0U; tile < WALLPAPER_ANIMATION_TILE_COUNT; ++tile) {
        record_zero = append_repeat_tile(builder, record_zero, tile, UINT16_C(0x1234));
    }
    const uint32_t record_one = (record_zero + 3U) & ~UINT32_C(3);
    const uint32_t payload_end = append_repeat_tile(
        builder, record_one, 0U, UINT16_C(0xabcd));

    fill_frame(frame, UINT16_C(0x1234));
    const uint32_t frame_zero_crc = crc32(frame, sizeof(frame));
    apply_tile_zero(frame, UINT16_C(0xabcd));
    const uint32_t frame_one_crc = crc32(frame, sizeof(frame));
    assert(frame_zero_crc == UINT32_C(0xc214ed83));
    assert(frame_one_crc == UINT32_C(0x9a1b0745));

    memcpy(builder->bytes, "EEPA", 4U);
    builder->bytes[4] = 1U;
    builder->bytes[5] = 1U;
    builder->bytes[6] = 16U;
    builder->bytes[7] = 16U;
    put_u16(builder->bytes, 8U, 466U);
    put_u16(builder->bytes, 10U, 466U);
    put_u16(builder->bytes, 12U, 2U);
    put_u16(builder->bytes, 14U, DIRECTORY_BYTES);
    put_u32(builder->bytes, 16U, 200U);
    put_u32(builder->bytes, 20U, HEADER_BYTES);
    put_u32(builder->bytes, 24U, payload_offset);
    put_u32(builder->bytes, 28U, payload_end);
    put_u32(builder->bytes, 32U, 0U);
    refresh_header_crc(builder);

    put_u32(builder->bytes, HEADER_BYTES, payload_offset);
    put_u32(builder->bytes, HEADER_BYTES + 4U, record_zero - payload_offset);
    put_u16(builder->bytes, HEADER_BYTES + 8U, 100U);
    put_u16(builder->bytes, HEADER_BYTES + 10U, 1U);
    put_u16(builder->bytes, HEADER_BYTES + 12U, WALLPAPER_ANIMATION_TILE_COUNT);
    put_u32(builder->bytes, HEADER_BYTES + 16U, frame_zero_crc);

    put_u32(builder->bytes, HEADER_BYTES + DIRECTORY_BYTES, record_one);
    put_u32(builder->bytes, HEADER_BYTES + DIRECTORY_BYTES + 4U,
            payload_end - record_one);
    put_u16(builder->bytes, HEADER_BYTES + DIRECTORY_BYTES + 8U, 100U);
    put_u16(builder->bytes, HEADER_BYTES + DIRECTORY_BYTES + 10U, 0U);
    put_u16(builder->bytes, HEADER_BYTES + DIRECTORY_BYTES + 12U, 1U);
    put_u32(builder->bytes, HEADER_BYTES + DIRECTORY_BYTES + 16U, frame_one_crc);
    builder->length = payload_end;
}

static void replace_delta_tile_encoding(
    package_builder_t *builder, const uint8_t *encoded,
    uint16_t encoded_length, const uint16_t pixels[256])
{
    uint8_t frame[WALLPAPER_ANIMATION_FRAME_BYTES];
    const uint32_t directory = HEADER_BYTES + DIRECTORY_BYTES;
    const uint32_t record_offset = get_u32(builder->bytes, directory);
    const uint32_t encoded_offset = record_offset + TILE_RECORD_HEADER_BYTES;
    assert(encoded_length <= WALLPAPER_ANIMATION_TILE_SCRATCH_BYTES);
    assert(encoded_offset + encoded_length <= PACKAGE_CAPACITY);
    memcpy(builder->bytes + encoded_offset, encoded, encoded_length);
    put_u16(builder->bytes, record_offset + 6U, encoded_length);
    put_u32(builder->bytes, directory + 4U,
            TILE_RECORD_HEADER_BYTES + encoded_length);
    builder->length = encoded_offset + encoded_length;
    put_u32(builder->bytes, 28U, builder->length);

    fill_frame(frame, UINT16_C(0x1234));
    for (uint16_t y = 0U; y < 16U; ++y) {
        for (uint16_t x = 0U; x < 16U; ++x) {
            put_u16(frame, (uint32_t)(y * 466U + x) * 2U,
                    pixels[(uint16_t)(y * 16U + x)]);
        }
    }
    put_u32(builder->bytes, directory + 16U, crc32(frame, sizeof(frame)));
    refresh_header_crc(builder);
}

static wallpaper_animation_status_t validate_package(
    package_builder_t *builder)
{
    uint8_t frame[WALLPAPER_ANIMATION_FRAME_BYTES];
    uint8_t scratch[WALLPAPER_ANIMATION_TILE_SCRATCH_BYTES];
    wallpaper_animation_source_t source = memory_source(
        builder->bytes, builder->length);
    return wallpaper_animation_validate(
        &source, frame, sizeof(frame), scratch, sizeof(scratch), NULL);
}

static void assert_invalid(package_builder_t *builder)
{
    uint8_t frame[WALLPAPER_ANIMATION_FRAME_BYTES];
    uint8_t scratch[WALLPAPER_ANIMATION_TILE_SCRATCH_BYTES];
    wallpaper_animation_source_t source = memory_source(
        builder->bytes, builder->length);
    assert(wallpaper_animation_validate(
               &source, frame, sizeof(frame), scratch, sizeof(scratch), NULL) !=
           WALLPAPER_ANIMATION_OK);
}

static void test_two_frame_package(void)
{
    package_builder_t package;
    uint8_t frame[WALLPAPER_ANIMATION_FRAME_BYTES];
    uint8_t scratch[WALLPAPER_ANIMATION_TILE_SCRATCH_BYTES];
    wallpaper_animation_directory_t directory;
    build_package(&package);
    wallpaper_animation_source_t source = memory_source(
        package.bytes, package.length);

    assert(wallpaper_animation_read_directory(&source, &directory) ==
           WALLPAPER_ANIMATION_OK);
    assert(directory.header.frame_count == 2U);
    assert(wallpaper_animation_decode_frame_at(
               &source, &directory, 0U, frame, sizeof(frame), scratch,
               sizeof(scratch)) ==
           WALLPAPER_ANIMATION_OK);
    assert(crc32(frame, sizeof(frame)) == UINT32_C(0xc214ed83));
    assert(wallpaper_animation_decode_frame_at(
               &source, &directory, 1U, frame, sizeof(frame), scratch,
               sizeof(scratch)) ==
           WALLPAPER_ANIMATION_OK);
    assert(crc32(frame, sizeof(frame)) == UINT32_C(0x9a1b0745));
    assert(wallpaper_animation_validate(&source, frame, sizeof(frame), scratch,
                                        sizeof(scratch), NULL) ==
           WALLPAPER_ANIMATION_OK);

    wallpaper_animation_directory_t forged = directory;
    forged.frames[0].record_offset += 4U;
    assert(wallpaper_animation_decode_frame_at(
               &source, &forged, 0U, frame, sizeof(frame), scratch,
               sizeof(scratch)) == WALLPAPER_ANIMATION_FRAME_INVALID);
    assert(wallpaper_animation_decode_frame_at(
               &source, &directory, directory.header.frame_count,
               frame, sizeof(frame), scratch, sizeof(scratch)) ==
           WALLPAPER_ANIMATION_FRAME_INVALID);

    package.bytes[40] = 1U;
    wallpaper_animation_header_t header;
    assert(wallpaper_animation_read_header(&source, &header) ==
           WALLPAPER_ANIMATION_RESERVED_NONZERO);
}

static void test_prefetched_dense_path_matches_strict_decode(void)
{
    package_builder_t package;
    wallpaper_animation_directory_t directory;
    static uint8_t strict_frame[WALLPAPER_ANIMATION_FRAME_BYTES];
    static uint8_t fast_frame[WALLPAPER_ANIMATION_FRAME_BYTES];
    uint8_t scratch[WALLPAPER_ANIMATION_TILE_SCRATCH_BYTES];
    build_package(&package);
    wallpaper_animation_source_t source = memory_source(
        package.bytes, package.length);
    assert(wallpaper_animation_read_directory(&source, &directory) ==
           WALLPAPER_ANIMATION_OK);
    assert(wallpaper_animation_frame_prefers_dense_path(
        &directory.frames[0]));
    assert(!wallpaper_animation_frame_prefers_dense_path(
        &directory.frames[1]));
    wallpaper_animation_frame_t threshold = {
        .changed_tile_count =
            WALLPAPER_ANIMATION_DENSE_TILE_THRESHOLD - 1U,
    };
    assert(!wallpaper_animation_frame_prefers_dense_path(&threshold));
    ++threshold.changed_tile_count;
    assert(wallpaper_animation_frame_prefers_dense_path(&threshold));

    memset(strict_frame, 0, sizeof(strict_frame));
    memset(fast_frame, 0, sizeof(fast_frame));
    assert(wallpaper_animation_decode_frame_at(
               &source, &directory, 0U, strict_frame,
               sizeof(strict_frame), scratch, sizeof(scratch)) ==
           WALLPAPER_ANIMATION_OK);
    const uint32_t record_offset = directory.frames[0].record_offset;
    const size_t record_span =
        directory.frames[1].record_offset - record_offset;
    assert(wallpaper_animation_decode_prefetched_frame(
               &directory, 0U, &package.bytes[record_offset], record_span,
               fast_frame, sizeof(fast_frame)) ==
           WALLPAPER_ANIMATION_OK);
    assert(memcmp(strict_frame, fast_frame, sizeof(strict_frame)) == 0);
    assert(wallpaper_animation_decode_prefetched_frame(
               &directory, 0U, &package.bytes[record_offset],
               record_span - 1U, fast_frame, sizeof(fast_frame)) ==
           WALLPAPER_ANIMATION_FRAME_INVALID);

    assert(wallpaper_animation_decode_frame_at(
               &source, &directory, 1U, strict_frame,
               sizeof(strict_frame), scratch, sizeof(scratch)) ==
           WALLPAPER_ANIMATION_OK);
    const uint32_t sparse_offset = directory.frames[1].record_offset;
    const size_t sparse_span = directory.header.total_length - sparse_offset;
    assert(wallpaper_animation_decode_prefetched_frame(
               &directory, 1U, &package.bytes[sparse_offset], sparse_span,
               fast_frame, sizeof(fast_frame)) == WALLPAPER_ANIMATION_OK);
    assert(memcmp(strict_frame, fast_frame, sizeof(strict_frame)) == 0);
}

static void test_directory_seals_extents_and_decode_checks_records(void)
{
    package_builder_t package;
    wallpaper_animation_directory_t directory;
    uint8_t frame[WALLPAPER_ANIMATION_FRAME_BYTES];
    uint8_t scratch[WALLPAPER_ANIMATION_TILE_SCRATCH_BYTES];

    build_package(&package);
    put_u32(
        package.bytes, HEADER_BYTES + DIRECTORY_BYTES,
        HEADER_BYTES + 2U * DIRECTORY_BYTES);
    wallpaper_animation_source_t source = memory_source(
        package.bytes, package.length);
    assert(wallpaper_animation_read_directory(&source, &directory) ==
           WALLPAPER_ANIMATION_DIRECTORY_INVALID);

    build_package(&package);
    const uint32_t first_record = HEADER_BYTES + 2U * DIRECTORY_BYTES;
    const uint32_t second_tile = first_record + 14U;
    put_u16(package.bytes, second_tile, 0U);
    source = memory_source(package.bytes, package.length);
    assert(wallpaper_animation_read_directory(&source, &directory) ==
           WALLPAPER_ANIMATION_OK);
    fill_frame(frame, UINT16_C(0x1234));
    assert(wallpaper_animation_decode_frame_at(
               &source, &directory, 0U, frame, sizeof(frame), scratch,
               sizeof(scratch)) == WALLPAPER_ANIMATION_TILE_INVALID);

    build_package(&package);
    memory_source_t truncated_memory = {
        .bytes = package.bytes,
        .length = package.length - 1U,
    };
    source = (wallpaper_animation_source_t){
        .read_at = memory_read_at,
        .ctx = &truncated_memory,
        .length = package.length,
    };
    assert(wallpaper_animation_read_directory(&source, &directory) ==
           WALLPAPER_ANIMATION_OK);
    assert(wallpaper_animation_decode_frame_at(
               &source, &directory, 0U, frame, sizeof(frame), scratch,
               sizeof(scratch)) == WALLPAPER_ANIMATION_OK);
    assert(wallpaper_animation_decode_frame_at(
               &source, &directory, 1U, frame, sizeof(frame), scratch,
               sizeof(scratch)) == WALLPAPER_ANIMATION_READ_FAILED);
}

static void test_adversarial_packages(void)
{
    package_builder_t package;
    const uint32_t tile_zero = HEADER_BYTES + 2U * DIRECTORY_BYTES;
    build_package(&package);
    package.bytes[36] ^= 1U;
    assert_invalid(&package);

    build_package(&package);
    package.length = HEADER_BYTES + DIRECTORY_BYTES;
    assert_invalid(&package);

    build_package(&package);
    package.bytes[40] = 1U;
    assert_invalid(&package);

    build_package(&package);
    put_u32(package.bytes, HEADER_BYTES + DIRECTORY_BYTES, HEADER_BYTES + 40U);
    assert_invalid(&package);

    build_package(&package);
    put_u16(package.bytes, HEADER_BYTES + DIRECTORY_BYTES + 12U, 0U);
    assert_invalid(&package);

    build_package(&package);
    put_u16(package.bytes, tile_zero + 14U, 0U);
    assert_invalid(&package);

    build_package(&package);
    put_u16(package.bytes, tile_zero, 1U);
    put_u16(package.bytes, tile_zero + 14U, 0U);
    assert_invalid(&package);

    build_package(&package);
    put_u16(package.bytes, HEADER_BYTES + 12U, 899U);
    assert_invalid(&package);

    build_package(&package);
    put_u16(package.bytes, tile_zero + 4U, 255U);
    assert_invalid(&package);

    build_package(&package);
    package.bytes[tile_zero + 11U] = 0U;
    assert_invalid(&package);

    build_package(&package);
    put_u16(package.bytes, tile_zero + 6U, 2U);
    assert_invalid(&package);

    build_package(&package);
    put_u32(package.bytes, HEADER_BYTES + 16U, 0U);
    assert_invalid(&package);

    build_package(&package);
    put_u16(package.bytes, 12U, 121U);
    refresh_header_crc(&package);
    assert_invalid(&package);

    build_package(&package);
    put_u32(package.bytes, 16U, 12001U);
    refresh_header_crc(&package);
    assert_invalid(&package);

    build_package(&package);
    put_u32(package.bytes, 28U, 5242881U);
    refresh_header_crc(&package);
    package.length = 5242881U;
    assert_invalid(&package);
}

static void test_packbits_requires_canonical_tokenization(void)
{
    package_builder_t package;
    uint16_t pixels[256];
    uint8_t encoded[WALLPAPER_ANIMATION_TILE_SCRATCH_BYTES];
    uint32_t cursor;

    for (uint16_t index = 0U; index < 256U; ++index) {
        pixels[index] = UINT16_C(0xabcd);
    }
    cursor = 0U;
    for (uint16_t token = 0U; token < 2U; ++token) {
        encoded[cursor++] = UINT8_C(0x7f);
        for (uint16_t index = 0U; index < 128U; ++index) {
            put_u16(encoded, cursor, UINT16_C(0xabcd));
            cursor += 2U;
        }
    }
    build_package(&package);
    replace_delta_tile_encoding(
        &package, encoded, (uint16_t)cursor, pixels);
    wallpaper_animation_status_t status = validate_package(&package);
    fprintf(stderr, "literalized_repeat_status=%d\n", (int)status);
    assert(status == WALLPAPER_ANIMATION_RLE_INVALID);

    cursor = 0U;
    encoded[cursor++] = UINT8_C(0xfe);
    put_u16(encoded, cursor, UINT16_C(0xabcd));
    cursor += 2U;
    encoded[cursor++] = UINT8_C(0xff);
    put_u16(encoded, cursor, UINT16_C(0xabcd));
    cursor += 2U;
    encoded[cursor++] = 0U;
    put_u16(encoded, cursor, UINT16_C(0xabcd));
    cursor += 2U;
    build_package(&package);
    replace_delta_tile_encoding(
        &package, encoded, (uint16_t)cursor, pixels);
    status = validate_package(&package);
    fprintf(stderr, "nonmaximal_repeat_status=%d\n", (int)status);
    assert(status == WALLPAPER_ANIMATION_RLE_INVALID);

    for (uint16_t index = 0U; index < 256U; ++index) {
        pixels[index] = (uint16_t)(index + 1U);
    }
    cursor = 0U;
    const uint16_t literal_lengths[] = {64U, 64U, 128U};
    uint16_t pixel_index = 0U;
    for (size_t token = 0U;
         token < sizeof(literal_lengths) / sizeof(literal_lengths[0]);
         ++token) {
        const uint16_t length = literal_lengths[token];
        encoded[cursor++] = (uint8_t)(length - 1U);
        for (uint16_t index = 0U; index < length; ++index) {
            put_u16(encoded, cursor, pixels[pixel_index++]);
            cursor += 2U;
        }
    }
    build_package(&package);
    replace_delta_tile_encoding(
        &package, encoded, (uint16_t)cursor, pixels);
    status = validate_package(&package);
    fprintf(stderr, "avoidable_literal_split_status=%d\n", (int)status);
    assert(status == WALLPAPER_ANIMATION_RLE_INVALID);
}

static void test_packbits_canonical_run_boundaries(void)
{
    package_builder_t package;
    uint16_t pixels[256];
    const uint8_t encoded[] = {
        0xfe, 0x11, 0x11,
        0xff, 0x22, 0x22,
        0x00, 0x22, 0x22,
    };
    for (uint16_t index = 0U; index < 127U; ++index) {
        pixels[index] = UINT16_C(0x1111);
    }
    for (uint16_t index = 127U; index < 256U; ++index) {
        pixels[index] = UINT16_C(0x2222);
    }
    build_package(&package);
    replace_delta_tile_encoding(
        &package, encoded, (uint16_t)sizeof(encoded), pixels);
    assert(validate_package(&package) == WALLPAPER_ANIMATION_OK);

    build_package(&package);
    assert(validate_package(&package) == WALLPAPER_ANIMATION_OK);
}

int main(void)
{
    test_two_frame_package();
    test_prefetched_dense_path_matches_strict_decode();
    test_directory_seals_extents_and_decode_checks_records();
    test_adversarial_packages();
    test_packbits_requires_canonical_tokenization();
    test_packbits_canonical_run_boundaries();
    puts("WALLPAPER_ANIMATION_PACKAGE_TESTS_OK");
    return 0;
}
