#ifndef EEBADGE_WALLPAPER_ANIMATION_H
#define EEBADGE_WALLPAPER_ANIMATION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WALLPAPER_ANIMATION_FRAME_BYTES UINT32_C(434312)
#define WALLPAPER_ANIMATION_MAX_PACKAGE_BYTES UINT32_C(5242880)
#define WALLPAPER_ANIMATION_MAX_FRAMES 120U
#define WALLPAPER_ANIMATION_TILE_COUNT 900U
#define WALLPAPER_ANIMATION_TILE_SCRATCH_BYTES 768U
#define WALLPAPER_ANIMATION_DENSE_TILE_THRESHOLD 450U

typedef size_t (*wallpaper_animation_read_at_fn)(
    void *ctx, uint32_t offset, uint8_t *bytes, size_t length);

typedef struct {
    wallpaper_animation_read_at_fn read_at;
    void *ctx;
    uint32_t length;
} wallpaper_animation_source_t;

typedef struct {
    uint16_t frame_count;
    uint32_t total_duration_ticks;
    uint32_t payload_offset;
    uint32_t total_length;
} wallpaper_animation_header_t;

typedef struct {
    uint32_t record_offset;
    uint32_t record_length;
    uint16_t duration_ticks;
    uint16_t flags;
    uint16_t changed_tile_count;
    uint32_t decoded_crc32;
} wallpaper_animation_frame_t;

typedef struct {
    wallpaper_animation_header_t header;
    wallpaper_animation_frame_t frames[WALLPAPER_ANIMATION_MAX_FRAMES];
    uint32_t source_length;
    uint32_t seal;
} wallpaper_animation_directory_t;

typedef enum {
    WALLPAPER_ANIMATION_OK = 0,
    WALLPAPER_ANIMATION_INVALID_ARGUMENT,
    WALLPAPER_ANIMATION_READ_FAILED,
    WALLPAPER_ANIMATION_LENGTH_INVALID,
    WALLPAPER_ANIMATION_HEADER_INVALID,
    WALLPAPER_ANIMATION_HEADER_CRC_MISMATCH,
    WALLPAPER_ANIMATION_RESERVED_NONZERO,
    WALLPAPER_ANIMATION_DIRECTORY_INVALID,
    WALLPAPER_ANIMATION_FRAME_INVALID,
    WALLPAPER_ANIMATION_TILE_INVALID,
    WALLPAPER_ANIMATION_RLE_INVALID,
    WALLPAPER_ANIMATION_FRAME_CRC_MISMATCH
} wallpaper_animation_status_t;

wallpaper_animation_status_t wallpaper_animation_read_header(
    const wallpaper_animation_source_t *source,
    wallpaper_animation_header_t *header);

wallpaper_animation_status_t wallpaper_animation_read_directory(
    const wallpaper_animation_source_t *source,
    wallpaper_animation_directory_t *directory);

wallpaper_animation_status_t wallpaper_animation_decode_frame_at(
    const wallpaper_animation_source_t *source,
    const wallpaper_animation_directory_t *directory,
    uint16_t frame_index, uint8_t *output,
    size_t output_length, uint8_t *scratch, size_t scratch_length);

bool wallpaper_animation_frame_prefers_dense_path(
    const wallpaper_animation_frame_t *frame);

/* Playback-only fast path for an immutable, already verified EEPA blob. */
wallpaper_animation_status_t wallpaper_animation_decode_prefetched_frame(
    const wallpaper_animation_directory_t *directory,
    uint16_t frame_index, const uint8_t *record, size_t record_span_length,
    uint8_t *output, size_t output_length);

wallpaper_animation_status_t wallpaper_animation_validate(
    const wallpaper_animation_source_t *source, uint8_t *frame,
    size_t frame_length, uint8_t *scratch, size_t scratch_length,
    uint16_t *validated_frame_count);

#endif
