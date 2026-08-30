#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "eebadge/wallpaper_animation.h"

#define PACKAGE_CAPACITY WALLPAPER_ANIMATION_MAX_PACKAGE_BYTES
#define HEADER_BYTES UINT32_C(64)
#define DIRECTORY_BYTES UINT32_C(16)

typedef struct {
    uint8_t bytes[PACKAGE_CAPACITY];
    uint32_t length;
} package_builder_t;

typedef struct {
    const uint8_t *bytes;
    uint32_t length;
    uint32_t read_calls;
    uint32_t last_offset;
    size_t last_length;
} memory_source_t;

static package_builder_t s_package;
static uint8_t s_frame[WALLPAPER_ANIMATION_FRAME_BYTES];

static bool load_tracked_package(const char *path, package_builder_t *package)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL || fseek(file, 0L, SEEK_END) != 0) {
        if (file != NULL) {
            fclose(file);
        }
        return false;
    }
    const long length = ftell(file);
    if (length < 0L || (uint64_t)length > sizeof(package->bytes) ||
        fseek(file, 0L, SEEK_SET) != 0) {
        fclose(file);
        return false;
    }
    package->length = (uint32_t)length;
    const bool complete =
        fread(package->bytes, 1U, package->length, file) == package->length;
    const bool closed = fclose(file) == 0;
    return complete && closed;
}

static size_t memory_read_at(void *ctx, uint32_t offset, uint8_t *bytes,
                             size_t length)
{
    memory_source_t *memory = ctx;
    ++memory->read_calls;
    memory->last_offset = offset;
    memory->last_length = length;
    if (offset > memory->length || length > memory->length - offset) {
        return 0U;
    }
    memcpy(bytes, memory->bytes + offset, length);
    return length;
}

static wallpaper_animation_source_t memory_source(
    memory_source_t *memory, const package_builder_t *package)
{
    *memory = (memory_source_t){
        .bytes = package->bytes,
        .length = package->length,
    };
    return (wallpaper_animation_source_t){
        .read_at = memory_read_at,
        .ctx = memory,
        .length = package->length,
    };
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

static uint32_t frame_offset(uint16_t frames, uint16_t index)
{
    return HEADER_BYTES + (uint32_t)frames * DIRECTORY_BYTES +
           (uint32_t)index * WALLPAPER_ANIMATION_FRAME_BYTES;
}

static void refresh_header_crc(package_builder_t *package)
{
    put_u32(package->bytes, 36U, crc32(package->bytes, 36U));
}

static void build_package(package_builder_t *package, uint16_t frames,
                          uint16_t duration)
{
    const uint32_t payload_offset = HEADER_BYTES +
                                    (uint32_t)frames * DIRECTORY_BYTES;
    uint32_t total_duration = 0U;

    assert(frames <= WALLPAPER_ANIMATION_MAX_FRAMES);
    memset(package, 0, sizeof(*package));
    package->length = frame_offset(frames, frames);
    for (uint16_t index = 0U; index < frames; ++index) {
        const uint32_t entry = HEADER_BYTES + (uint32_t)index * DIRECTORY_BYTES;
        const uint32_t offset = frame_offset(frames, index);
        memset(package->bytes + offset, (int)(index + 1U),
               WALLPAPER_ANIMATION_FRAME_BYTES);
        put_u32(package->bytes, entry, offset);
        put_u32(package->bytes, entry + 4U, WALLPAPER_ANIMATION_FRAME_BYTES);
        put_u16(package->bytes, entry + 8U, duration);
        put_u32(package->bytes, entry + 12U,
                crc32(package->bytes + offset,
                      WALLPAPER_ANIMATION_FRAME_BYTES));
        total_duration += duration;
    }

    memcpy(package->bytes, "EEPA", 4U);
    package->bytes[4] = WALLPAPER_ANIMATION_FORMAT_VERSION;
    package->bytes[5] = 1U;
    put_u16(package->bytes, 8U, WALLPAPER_ANIMATION_WIDTH);
    put_u16(package->bytes, 10U, WALLPAPER_ANIMATION_HEIGHT);
    put_u16(package->bytes, 12U, frames);
    put_u16(package->bytes, 14U, DIRECTORY_BYTES);
    put_u32(package->bytes, 16U, total_duration);
    put_u32(package->bytes, 20U, HEADER_BYTES);
    put_u32(package->bytes, 24U, payload_offset);
    put_u32(package->bytes, 28U, package->length);
    put_u32(package->bytes, 32U, WALLPAPER_ANIMATION_FRAME_BYTES);
    refresh_header_crc(package);
}

static void assert_directory_status(package_builder_t *package,
                                    wallpaper_animation_status_t expected)
{
    memory_source_t memory;
    wallpaper_animation_directory_t directory = {0};
    wallpaper_animation_source_t source = memory_source(&memory, package);
    assert(wallpaper_animation_read_directory(&source, &directory) == expected);
}

static void test_valid_two_frame_package_and_direct_read(void)
{
    memory_source_t memory;
    wallpaper_animation_header_t header = {0};
    wallpaper_animation_directory_t directory = {0};
    build_package(&s_package, 2U, 100U);
    wallpaper_animation_source_t source = memory_source(&memory, &s_package);

    assert(wallpaper_animation_read_directory(&source, &directory) ==
           WALLPAPER_ANIMATION_OK);
    assert(directory.header.version == 2U);
    assert(directory.header.frame_count == 2U);
    assert(directory.frames[1].offset ==
           64U + 2U * 16U + WALLPAPER_ANIMATION_FRAME_BYTES);

    memory.read_calls = 0U;
    assert(wallpaper_animation_read_frame(
               &source, &directory, 1U, s_frame, sizeof(s_frame)) ==
           WALLPAPER_ANIMATION_OK);
    assert(memory.read_calls == 1U);
    assert(memory.last_offset == directory.frames[1].offset);
    assert(memory.last_length == WALLPAPER_ANIMATION_FRAME_BYTES);
    assert(s_frame[0] == 2U);

    assert(wallpaper_animation_validate(
               &source, s_frame, sizeof(s_frame), &header.frame_count) ==
           WALLPAPER_ANIMATION_OK);
    assert(header.frame_count == 2U);

    s_package.bytes[4] = 1U;
    assert(wallpaper_animation_read_header(&source, &header) ==
           WALLPAPER_ANIMATION_UNSUPPORTED_VERSION);
}

static void test_tracked_raw_v2_fixtures(const char *valid_path,
                                         const char *bad_crc_path)
{
    memory_source_t memory;
    wallpaper_animation_directory_t directory = {0};

    assert(load_tracked_package(valid_path, &s_package));
    assert(s_package.length == UINT32_C(868720));
    wallpaper_animation_source_t source = memory_source(&memory, &s_package);
    assert(wallpaper_animation_read_directory(&source, &directory) ==
           WALLPAPER_ANIMATION_OK);
    assert(directory.header.version == 2U);
    assert(directory.header.frame_count == 2U);
    assert(directory.header.total_duration_ticks == 200U);
    assert(directory.header.payload_offset == 96U);
    assert(directory.header.total_length == UINT32_C(868720));
    assert(directory.frames[0].offset == 96U);
    assert(directory.frames[0].length == WALLPAPER_ANIMATION_FRAME_BYTES);
    assert(directory.frames[0].duration_ticks == 100U);
    assert(directory.frames[1].offset == UINT32_C(434408));
    assert(directory.frames[1].length == WALLPAPER_ANIMATION_FRAME_BYTES);
    assert(directory.frames[1].duration_ticks == 100U);

    assert(wallpaper_animation_read_frame(
               &source, &directory, 0U, s_frame, sizeof(s_frame)) ==
           WALLPAPER_ANIMATION_OK);
    for (size_t index = 0U; index < sizeof(s_frame); ++index) {
        assert(s_frame[index] == 0U);
    }
    assert(wallpaper_animation_read_frame(
               &source, &directory, 1U, s_frame, sizeof(s_frame)) ==
           WALLPAPER_ANIMATION_OK);
    assert(s_frame[0] == 0x00U);
    assert(s_frame[1] == 0xf8U);
    for (size_t index = 2U; index < sizeof(s_frame); ++index) {
        assert(s_frame[index] == 0U);
    }

    assert(load_tracked_package(bad_crc_path, &s_package));
    source = memory_source(&memory, &s_package);
    memset(&directory, 0, sizeof(directory));
    assert(wallpaper_animation_read_directory(&source, &directory) ==
           WALLPAPER_ANIMATION_OK);
    assert(wallpaper_animation_read_frame(
               &source, &directory, 1U, s_frame, sizeof(s_frame)) ==
           WALLPAPER_ANIMATION_FRAME_CRC_MISMATCH);
}

static void test_valid_twelve_frame_package(void)
{
    memory_source_t memory;
    wallpaper_animation_directory_t directory = {0};
    uint16_t validated = 0U;
    build_package(&s_package, 12U, 100U);
    wallpaper_animation_source_t source = memory_source(&memory, &s_package);
    assert(wallpaper_animation_read_directory(&source, &directory) ==
           WALLPAPER_ANIMATION_OK);
    assert(directory.header.frame_count == 12U);
    assert(wallpaper_animation_validate(
               &source, s_frame, sizeof(s_frame), &validated) ==
           WALLPAPER_ANIMATION_OK);
    assert(validated == 12U);
}

static void poison_directory_padding_and_inactive_frames(
    wallpaper_animation_directory_t *directory)
{
    uint8_t *bytes = (uint8_t *)directory;
    const size_t header_padding_start =
        offsetof(wallpaper_animation_directory_t, header) +
        offsetof(wallpaper_animation_header_t, version) + sizeof(uint8_t);
    const size_t header_padding_end =
        offsetof(wallpaper_animation_directory_t, header) +
        offsetof(wallpaper_animation_header_t, frame_count);

    memset(bytes + header_padding_start, UINT8_C(0xa5),
           header_padding_end - header_padding_start);
    for (uint16_t index = 0U;
         index < directory->header.frame_count;
         ++index) {
        const size_t frame_base =
            offsetof(wallpaper_animation_directory_t, frames) +
            (size_t)index * sizeof(directory->frames[0]);
        const size_t padding_start = frame_base +
            offsetof(wallpaper_animation_frame_t, duration_ticks) +
            sizeof(uint16_t);
        const size_t padding_end = frame_base +
            offsetof(wallpaper_animation_frame_t, crc32);
        memset(bytes + padding_start, UINT8_C(0xa5),
               padding_end - padding_start);
    }
    memset(&directory->frames[directory->header.frame_count], UINT8_C(0xa5),
           (WALLPAPER_ANIMATION_MAX_FRAMES - directory->header.frame_count) *
               sizeof(directory->frames[0]));
}

static void test_directory_seal_ignores_destination_padding(void)
{
    memory_source_t memory;
    wallpaper_animation_directory_t directory;
    build_package(&s_package, 2U, 100U);
    wallpaper_animation_source_t source = memory_source(&memory, &s_package);

    memset(&directory, UINT8_C(0xa5), sizeof(directory));
    assert(wallpaper_animation_read_directory(&source, &directory) ==
           WALLPAPER_ANIMATION_OK);
    poison_directory_padding_and_inactive_frames(&directory);
    assert(wallpaper_animation_read_frame(
               &source, &directory, 0U, s_frame, sizeof(s_frame)) ==
           WALLPAPER_ANIMATION_OK);
}

static void test_header_rejections(void)
{
    wallpaper_animation_header_t header = {0};
    memory_source_t memory;
    wallpaper_animation_source_t source;

    build_package(&s_package, 2U, 100U);
    put_u16(s_package.bytes, 12U, 1U);
    refresh_header_crc(&s_package);
    source = memory_source(&memory, &s_package);
    assert(wallpaper_animation_read_header(&source, &header) ==
           WALLPAPER_ANIMATION_HEADER_INVALID);

    build_package(&s_package, 2U, 100U);
    put_u16(s_package.bytes, 12U, 13U);
    refresh_header_crc(&s_package);
    source = memory_source(&memory, &s_package);
    assert(wallpaper_animation_read_header(&source, &header) ==
           WALLPAPER_ANIMATION_HEADER_INVALID);

    build_package(&s_package, 2U, 100U);
    s_package.bytes[4] = 1U;
    source = memory_source(&memory, &s_package);
    assert(wallpaper_animation_read_header(&source, &header) ==
           WALLPAPER_ANIMATION_UNSUPPORTED_VERSION);

    build_package(&s_package, 2U, 100U);
    put_u16(s_package.bytes, 8U, 465U);
    refresh_header_crc(&s_package);
    source = memory_source(&memory, &s_package);
    assert(wallpaper_animation_read_header(&source, &header) ==
           WALLPAPER_ANIMATION_HEADER_INVALID);

    build_package(&s_package, 2U, 100U);
    put_u32(s_package.bytes, 32U, WALLPAPER_ANIMATION_FRAME_BYTES - 1U);
    refresh_header_crc(&s_package);
    source = memory_source(&memory, &s_package);
    assert(wallpaper_animation_read_header(&source, &header) ==
           WALLPAPER_ANIMATION_HEADER_INVALID);

    build_package(&s_package, 2U, 100U);
    put_u32(s_package.bytes, 16U, 12001U);
    refresh_header_crc(&s_package);
    source = memory_source(&memory, &s_package);
    assert(wallpaper_animation_read_header(&source, &header) ==
           WALLPAPER_ANIMATION_HEADER_INVALID);

    build_package(&s_package, 2U, 100U);
    s_package.bytes[6] = 1U;
    source = memory_source(&memory, &s_package);
    assert(wallpaper_animation_read_header(&source, &header) ==
           WALLPAPER_ANIMATION_RESERVED_NONZERO);

    build_package(&s_package, 2U, 100U);
    s_package.bytes[40] = 1U;
    source = memory_source(&memory, &s_package);
    assert(wallpaper_animation_read_header(&source, &header) ==
           WALLPAPER_ANIMATION_RESERVED_NONZERO);

    build_package(&s_package, 2U, 100U);
    s_package.bytes[36] ^= 1U;
    source = memory_source(&memory, &s_package);
    assert(wallpaper_animation_read_header(&source, &header) ==
           WALLPAPER_ANIMATION_HEADER_CRC_MISMATCH);
}

static void test_length_rejections(void)
{
    memory_source_t memory;
    wallpaper_animation_header_t header = {0};
    wallpaper_animation_source_t source;

    build_package(&s_package, 2U, 100U);
    put_u32(s_package.bytes, 24U, 64U + 2U * 16U + 1U);
    refresh_header_crc(&s_package);
    source = memory_source(&memory, &s_package);
    assert(wallpaper_animation_read_header(&source, &header) ==
           WALLPAPER_ANIMATION_LENGTH_INVALID);

    build_package(&s_package, 2U, 100U);
    --s_package.length;
    source = memory_source(&memory, &s_package);
    assert(wallpaper_animation_read_header(&source, &header) ==
           WALLPAPER_ANIMATION_LENGTH_INVALID);

    build_package(&s_package, 2U, 100U);
    ++s_package.length;
    source = memory_source(&memory, &s_package);
    assert(wallpaper_animation_read_header(&source, &header) ==
           WALLPAPER_ANIMATION_LENGTH_INVALID);
}

static void test_directory_rejections(void)
{
    const uint32_t second_entry = HEADER_BYTES + DIRECTORY_BYTES;

    build_package(&s_package, 2U, 100U);
    put_u32(s_package.bytes, second_entry, frame_offset(2U, 1U) + 1U);
    assert_directory_status(&s_package, WALLPAPER_ANIMATION_DIRECTORY_INVALID);

    build_package(&s_package, 2U, 100U);
    put_u32(s_package.bytes, second_entry + 4U,
            WALLPAPER_ANIMATION_FRAME_BYTES - 1U);
    assert_directory_status(&s_package, WALLPAPER_ANIMATION_DIRECTORY_INVALID);

    build_package(&s_package, 2U, 100U);
    put_u16(s_package.bytes, second_entry + 8U, 99U);
    assert_directory_status(&s_package, WALLPAPER_ANIMATION_DIRECTORY_INVALID);

    build_package(&s_package, 2U, 100U);
    put_u16(s_package.bytes, second_entry + 10U, 1U);
    assert_directory_status(&s_package, WALLPAPER_ANIMATION_RESERVED_NONZERO);

    build_package(&s_package, 2U, 100U);
    put_u16(s_package.bytes, second_entry + 8U, 101U);
    assert_directory_status(&s_package, WALLPAPER_ANIMATION_DIRECTORY_INVALID);
}

static void test_frame_crc_and_argument_rejections(void)
{
    memory_source_t memory;
    wallpaper_animation_directory_t directory = {0};
    wallpaper_animation_source_t source;

    build_package(&s_package, 2U, 100U);
    s_package.bytes[frame_offset(2U, 1U)] ^= 1U;
    source = memory_source(&memory, &s_package);
    assert(wallpaper_animation_read_directory(&source, &directory) ==
           WALLPAPER_ANIMATION_OK);
    assert(wallpaper_animation_read_frame(
               &source, &directory, 1U, s_frame, sizeof(s_frame)) ==
           WALLPAPER_ANIMATION_FRAME_CRC_MISMATCH);
    assert(wallpaper_animation_validate(
               &source, s_frame, sizeof(s_frame), NULL) ==
           WALLPAPER_ANIMATION_FRAME_CRC_MISMATCH);

    build_package(&s_package, 2U, 100U);
    source = memory_source(&memory, &s_package);
    assert(wallpaper_animation_read_directory(&source, &directory) ==
           WALLPAPER_ANIMATION_OK);
    assert(wallpaper_animation_read_frame(
               &source, &directory, 2U, s_frame, sizeof(s_frame)) ==
           WALLPAPER_ANIMATION_INVALID_ARGUMENT);
    assert(wallpaper_animation_read_frame(
               &source, &directory, 0U, s_frame, sizeof(s_frame) - 1U) ==
           WALLPAPER_ANIMATION_INVALID_ARGUMENT);
    ++directory.frames[0].offset;
    assert(wallpaper_animation_read_frame(
               &source, &directory, 0U, s_frame, sizeof(s_frame)) ==
           WALLPAPER_ANIMATION_FRAME_INVALID);
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: %s VALID_EEPA BAD_FRAME_CRC_EEPA\n", argv[0]);
        return EXIT_FAILURE;
    }
    test_tracked_raw_v2_fixtures(argv[1], argv[2]);
    test_valid_two_frame_package_and_direct_read();
    test_valid_twelve_frame_package();
    test_directory_seal_ignores_destination_padding();
    test_header_rejections();
    test_length_rejections();
    test_directory_rejections();
    test_frame_crc_and_argument_rejections();
    puts("WALLPAPER_ANIMATION_PACKAGE_TESTS_OK");
    return 0;
}
