#include "eebadge/wallpaper_animation.h"

#include <stdbool.h>
#include <string.h>

#define EEPA_HEADER_BYTES UINT32_C(64)
#define EEPA_DIRECTORY_ENTRY_BYTES UINT32_C(20)
#define EEPA_TILE_RECORD_HEADER_BYTES UINT32_C(8)
#define EEPA_WIDTH UINT16_C(466)
#define EEPA_HEIGHT UINT16_C(466)
#define EEPA_TILE_WIDTH UINT16_C(16)
#define EEPA_TILE_HEIGHT UINT16_C(16)
#define EEPA_MIN_DURATION_TICKS UINT16_C(100)
#define EEPA_MAX_DURATION_TICKS UINT32_C(12000)

static uint16_t read_u16(const uint8_t *bytes)
{
    return (uint16_t)((uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8U));
}

static uint32_t read_u32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8U) |
           ((uint32_t)bytes[2] << 16U) | ((uint32_t)bytes[3] << 24U);
}

static uint32_t crc32_iso_hdlc(const uint8_t *bytes, size_t length)
{
    static const uint32_t nibble_table[16] = {
        UINT32_C(0x00000000), UINT32_C(0x1db71064),
        UINT32_C(0x3b6e20c8), UINT32_C(0x26d930ac),
        UINT32_C(0x76dc4190), UINT32_C(0x6b6b51f4),
        UINT32_C(0x4db26158), UINT32_C(0x5005713c),
        UINT32_C(0xedb88320), UINT32_C(0xf00f9344),
        UINT32_C(0xd6d6a3e8), UINT32_C(0xcb61b38c),
        UINT32_C(0x9b64c2b0), UINT32_C(0x86d3d2d4),
        UINT32_C(0xa00ae278), UINT32_C(0xbdbdf21c),
    };
    uint32_t crc = UINT32_C(0xffffffff);
    size_t index;
    for (index = 0U; index < length; ++index) {
        crc ^= bytes[index];
        crc = (crc >> 4U) ^ nibble_table[crc & UINT32_C(0x0f)];
        crc = (crc >> 4U) ^ nibble_table[crc & UINT32_C(0x0f)];
    }
    return ~crc;
}

bool wallpaper_animation_frame_prefers_dense_path(
    const wallpaper_animation_frame_t *frame)
{
    return frame != NULL &&
           frame->changed_tile_count >=
               WALLPAPER_ANIMATION_DENSE_TILE_THRESHOLD;
}

static wallpaper_animation_status_t read_exact(
    const wallpaper_animation_source_t *source, uint32_t offset,
    uint8_t *bytes, size_t length)
{
    if (source == NULL || source->read_at == NULL || bytes == NULL ||
        offset > source->length || length > (size_t)(source->length - offset)) {
        return WALLPAPER_ANIMATION_READ_FAILED;
    }
    if (source->read_at(source->ctx, offset, bytes, length) != length) {
        return WALLPAPER_ANIMATION_READ_FAILED;
    }
    return WALLPAPER_ANIMATION_OK;
}

static uint16_t tile_pixel_count(uint16_t tile_index)
{
    uint16_t width = EEPA_TILE_WIDTH;
    uint16_t height = EEPA_TILE_HEIGHT;
    if ((tile_index % 30U) == 29U) {
        width = 2U;
    }
    if ((tile_index / 30U) == 29U) {
        height = 2U;
    }
    return (uint16_t)(width * height);
}

static uint32_t tile_frame_offset(
    uint16_t tile_index, uint16_t tile_width, uint16_t pixel_index)
{
    const uint32_t frame_pixel =
        ((uint32_t)(tile_index / 30U) * EEPA_TILE_HEIGHT +
         (uint32_t)(pixel_index / tile_width)) * EEPA_WIDTH +
        (uint32_t)(tile_index % 30U) * EEPA_TILE_WIDTH +
        (uint32_t)(pixel_index % tile_width);
    return frame_pixel * 2U;
}

static bool tile_pixels_equal(
    const uint8_t *output, uint16_t tile_index, uint16_t tile_width,
    uint16_t left, uint16_t right)
{
    const uint32_t left_offset =
        tile_frame_offset(tile_index, tile_width, left);
    const uint32_t right_offset =
        tile_frame_offset(tile_index, tile_width, right);
    return output[left_offset] == output[right_offset] &&
           output[left_offset + 1U] == output[right_offset + 1U];
}

static bool canonical_rle_matches(
    const uint8_t *encoded, uint16_t encoded_length,
    const uint8_t *output, uint16_t tile_index, uint16_t tile_width,
    uint16_t decoded_pixels)
{
    uint32_t input = 0U;
    uint16_t pixel = 0U;
    while (pixel < decoded_pixels) {
        uint16_t run = 1U;
        while (run < 128U && pixel + run < decoded_pixels &&
               tile_pixels_equal(
                   output, tile_index, tile_width, pixel,
                   (uint16_t)(pixel + run))) {
            ++run;
        }
        if (run >= 2U) {
            const uint32_t output_offset =
                tile_frame_offset(tile_index, tile_width, pixel);
            if (input + 3U > encoded_length ||
                encoded[input] !=
                    (uint8_t)(UINT8_C(0x80) | (uint8_t)(run - 1U)) ||
                encoded[input + 1U] != output[output_offset] ||
                encoded[input + 2U] != output[output_offset + 1U]) {
                return false;
            }
            input += 3U;
            pixel = (uint16_t)(pixel + run);
            continue;
        }

        const uint16_t literal_start = pixel;
        uint16_t literal_length = 1U;
        while (literal_length < 128U &&
               literal_start + literal_length < decoded_pixels) {
            const uint16_t candidate =
                (uint16_t)(literal_start + literal_length);
            if (candidate + 1U < decoded_pixels &&
                tile_pixels_equal(
                    output, tile_index, tile_width, candidate,
                    (uint16_t)(candidate + 1U))) {
                break;
            }
            ++literal_length;
        }
        if (input + 1U + (uint32_t)literal_length * 2U > encoded_length ||
            encoded[input++] != (uint8_t)(literal_length - 1U)) {
            return false;
        }
        for (uint16_t index = 0U; index < literal_length; ++index) {
            const uint32_t output_offset = tile_frame_offset(
                tile_index, tile_width,
                (uint16_t)(literal_start + index));
            if (encoded[input] != output[output_offset] ||
                encoded[input + 1U] != output[output_offset + 1U]) {
                return false;
            }
            input += 2U;
        }
        pixel = (uint16_t)(literal_start + literal_length);
    }
    return input == encoded_length;
}

static wallpaper_animation_status_t read_directory_entry(
    const wallpaper_animation_source_t *source,
    const wallpaper_animation_header_t *header, uint16_t frame_index,
    wallpaper_animation_frame_t *frame)
{
    uint8_t bytes[EEPA_DIRECTORY_ENTRY_BYTES];
    uint32_t offset;
    wallpaper_animation_status_t status;
    if (frame_index >= header->frame_count) {
        return WALLPAPER_ANIMATION_DIRECTORY_INVALID;
    }
    offset = EEPA_HEADER_BYTES + (uint32_t)frame_index *
                                   EEPA_DIRECTORY_ENTRY_BYTES;
    status = read_exact(source, offset, bytes, sizeof(bytes));
    if (status != WALLPAPER_ANIMATION_OK) {
        return status;
    }
    if (read_u16(bytes + 14U) != 0U) {
        return WALLPAPER_ANIMATION_RESERVED_NONZERO;
    }
    frame->record_offset = read_u32(bytes);
    frame->record_length = read_u32(bytes + 4U);
    frame->duration_ticks = read_u16(bytes + 8U);
    frame->flags = read_u16(bytes + 10U);
    frame->changed_tile_count = read_u16(bytes + 12U);
    frame->decoded_crc32 = read_u32(bytes + 16U);
    return WALLPAPER_ANIMATION_OK;
}

static wallpaper_animation_status_t validate_frame_descriptor(
    const wallpaper_animation_header_t *header, uint16_t frame_index,
    const wallpaper_animation_frame_t *frame)
{
    if (frame->record_offset < header->payload_offset ||
        (frame->record_offset & 3U) != 0U || frame->record_length == 0U ||
        frame->record_offset > header->total_length ||
        frame->record_length > header->total_length - frame->record_offset ||
        frame->duration_ticks < EEPA_MIN_DURATION_TICKS ||
        (frame_index == 0U && frame->flags != 1U) ||
        (frame_index != 0U && frame->flags != 0U) ||
        (frame_index == 0U &&
         frame->changed_tile_count != WALLPAPER_ANIMATION_TILE_COUNT) ||
        (frame_index != 0U &&
         (frame->changed_tile_count == 0U ||
          frame->changed_tile_count > WALLPAPER_ANIMATION_TILE_COUNT))) {
        return WALLPAPER_ANIMATION_FRAME_INVALID;
    }
    return WALLPAPER_ANIMATION_OK;
}

static wallpaper_animation_status_t validate_directory(
    const wallpaper_animation_source_t *source,
    const wallpaper_animation_header_t *header,
    wallpaper_animation_directory_t *directory)
{
    uint32_t previous_end = header->payload_offset;
    uint32_t duration_total = 0U;
    uint16_t index;
    for (index = 0U; index < header->frame_count; ++index) {
        wallpaper_animation_frame_t frame;
        wallpaper_animation_status_t status = read_directory_entry(
            source, header, index, &frame);
        if (status != WALLPAPER_ANIMATION_OK) {
            return status;
        }
        status = validate_frame_descriptor(header, index, &frame);
        if (status != WALLPAPER_ANIMATION_OK) {
            return status;
        }
        if (frame.record_offset < previous_end ||
            (index == 0U && frame.record_offset != previous_end) ||
            frame.record_offset - previous_end > 3U) {
            return WALLPAPER_ANIMATION_DIRECTORY_INVALID;
        }
        previous_end = frame.record_offset + frame.record_length;
        duration_total += frame.duration_ticks;
        if (duration_total > EEPA_MAX_DURATION_TICKS) {
            return WALLPAPER_ANIMATION_DIRECTORY_INVALID;
        }
        directory->frames[index] = frame;
    }
    if (previous_end != header->total_length ||
        duration_total != header->total_duration_ticks) {
        return WALLPAPER_ANIMATION_DIRECTORY_INVALID;
    }
    return WALLPAPER_ANIMATION_OK;
}

wallpaper_animation_status_t wallpaper_animation_read_header(
    const wallpaper_animation_source_t *source,
    wallpaper_animation_header_t *header)
{
    uint8_t bytes[EEPA_HEADER_BYTES];
    uint16_t frame_count;
    uint32_t directory_offset;
    uint32_t payload_offset;
    uint32_t total_length;
    uint32_t expected_payload_offset;
    uint32_t index;
    wallpaper_animation_status_t status;
    if (source == NULL || header == NULL) {
        return WALLPAPER_ANIMATION_INVALID_ARGUMENT;
    }
    if (source->length > WALLPAPER_ANIMATION_MAX_PACKAGE_BYTES ||
        source->length < EEPA_HEADER_BYTES) {
        return WALLPAPER_ANIMATION_LENGTH_INVALID;
    }
    status = read_exact(source, 0U, bytes, sizeof(bytes));
    if (status != WALLPAPER_ANIMATION_OK) {
        return status;
    }
    if (bytes[0] != 'E' || bytes[1] != 'E' || bytes[2] != 'P' ||
        bytes[3] != 'A' || bytes[4] != 1U || bytes[5] != 1U ||
        bytes[6] != EEPA_TILE_WIDTH || bytes[7] != EEPA_TILE_HEIGHT ||
        read_u16(bytes + 8U) != EEPA_WIDTH ||
        read_u16(bytes + 10U) != EEPA_HEIGHT ||
        read_u16(bytes + 14U) != EEPA_DIRECTORY_ENTRY_BYTES ||
        read_u32(bytes + 20U) != EEPA_HEADER_BYTES || read_u32(bytes + 32U) != 0U) {
        return WALLPAPER_ANIMATION_HEADER_INVALID;
    }
    if (read_u32(bytes + 36U) != crc32_iso_hdlc(bytes, 36U)) {
        return WALLPAPER_ANIMATION_HEADER_CRC_MISMATCH;
    }
    for (index = 40U; index < EEPA_HEADER_BYTES; ++index) {
        if (bytes[index] != 0U) {
            return WALLPAPER_ANIMATION_RESERVED_NONZERO;
        }
    }
    frame_count = read_u16(bytes + 12U);
    total_length = read_u32(bytes + 28U);
    directory_offset = read_u32(bytes + 20U);
    payload_offset = read_u32(bytes + 24U);
    expected_payload_offset = EEPA_HEADER_BYTES +
                              (uint32_t)frame_count * EEPA_DIRECTORY_ENTRY_BYTES;
    if (frame_count < 2U || frame_count > WALLPAPER_ANIMATION_MAX_FRAMES ||
        read_u32(bytes + 16U) > EEPA_MAX_DURATION_TICKS ||
        payload_offset != expected_payload_offset ||
        directory_offset + (uint32_t)frame_count * EEPA_DIRECTORY_ENTRY_BYTES !=
            payload_offset ||
        total_length != source->length ||
        total_length > WALLPAPER_ANIMATION_MAX_PACKAGE_BYTES ||
        payload_offset >= total_length) {
        return WALLPAPER_ANIMATION_LENGTH_INVALID;
    }
    header->frame_count = frame_count;
    header->total_duration_ticks = read_u32(bytes + 16U);
    header->payload_offset = payload_offset;
    header->total_length = total_length;
    return WALLPAPER_ANIMATION_OK;
}

static uint32_t directory_seal(
    const wallpaper_animation_directory_t *directory)
{
    return crc32_iso_hdlc(
        (const uint8_t *)directory,
        offsetof(wallpaper_animation_directory_t, seal));
}

wallpaper_animation_status_t wallpaper_animation_read_directory(
    const wallpaper_animation_source_t *source,
    wallpaper_animation_directory_t *directory)
{
    wallpaper_animation_directory_t parsed;
    wallpaper_animation_status_t status;
    if (source == NULL || directory == NULL) {
        return WALLPAPER_ANIMATION_INVALID_ARGUMENT;
    }
    memset(&parsed, 0, sizeof(parsed));
    status = wallpaper_animation_read_header(source, &parsed.header);
    if (status != WALLPAPER_ANIMATION_OK) {
        return status;
    }
    parsed.source_length = source->length;
    status = validate_directory(source, &parsed.header, &parsed);
    if (status != WALLPAPER_ANIMATION_OK) {
        return status;
    }
    parsed.seal = directory_seal(&parsed);
    *directory = parsed;
    return WALLPAPER_ANIMATION_OK;
}

static bool directory_is_valid(
    const wallpaper_animation_source_t *source,
    const wallpaper_animation_directory_t *directory)
{
    return source != NULL && directory != NULL &&
           directory->source_length == source->length &&
           directory->header.total_length == source->length &&
           directory->header.frame_count >= 2U &&
           directory->header.frame_count <= WALLPAPER_ANIMATION_MAX_FRAMES &&
           directory->seal == directory_seal(directory);
}

static wallpaper_animation_status_t decode_tile(
    const wallpaper_animation_source_t *source, uint32_t *cursor,
    uint32_t end, bool have_previous_tile, uint16_t previous_tile,
    uint16_t *decoded_tile, uint8_t *output, uint8_t *scratch,
    size_t scratch_length)
{
    uint8_t tile_header[EEPA_TILE_RECORD_HEADER_BYTES];
    uint16_t tile_index;
    uint16_t decoded_pixels;
    uint16_t encoded_length;
    uint32_t input = 0U;
    uint16_t produced = 0U;
    uint16_t tile_width;
    uint16_t tile_column = 0U;
    uint32_t output_offset;
    wallpaper_animation_status_t status;
    if (*cursor > end || end - *cursor < EEPA_TILE_RECORD_HEADER_BYTES) {
        return WALLPAPER_ANIMATION_TILE_INVALID;
    }
    status = read_exact(source, *cursor, tile_header, sizeof(tile_header));
    if (status != WALLPAPER_ANIMATION_OK) {
        return status;
    }
    tile_index = read_u16(tile_header);
    decoded_pixels = read_u16(tile_header + 4U);
    encoded_length = read_u16(tile_header + 6U);
    if (tile_index >= WALLPAPER_ANIMATION_TILE_COUNT ||
        (have_previous_tile && tile_index <= previous_tile) ||
        tile_header[2] != 1U ||
        tile_header[3] != 0U || decoded_pixels != tile_pixel_count(tile_index) ||
        encoded_length == 0U || encoded_length > scratch_length ||
        encoded_length > end - *cursor - EEPA_TILE_RECORD_HEADER_BYTES) {
        return WALLPAPER_ANIMATION_TILE_INVALID;
    }
    status = read_exact(source, *cursor + EEPA_TILE_RECORD_HEADER_BYTES, scratch,
                        encoded_length);
    if (status != WALLPAPER_ANIMATION_OK) {
        return status;
    }
    tile_width = (tile_index % 30U) == 29U ? 2U : EEPA_TILE_WIDTH;
    output_offset =
        (((uint32_t)(tile_index / 30U) * EEPA_TILE_HEIGHT) * EEPA_WIDTH +
         (uint32_t)(tile_index % 30U) * EEPA_TILE_WIDTH) * 2U;
    while (input < encoded_length) {
        uint8_t control = scratch[input++];
        uint16_t run = (uint16_t)((control & UINT8_C(0x7f)) + 1U);
        bool repeat = (control & UINT8_C(0x80)) != 0U;
        if (produced > decoded_pixels || run > decoded_pixels - produced ||
            (!repeat && (uint32_t)encoded_length - input < (uint32_t)run * 2U) ||
            (repeat && (uint32_t)encoded_length - input < 2U)) {
            return WALLPAPER_ANIMATION_RLE_INVALID;
        }
        uint16_t remaining = run;
        uint32_t literal_offset = input;
        while (remaining != 0U) {
            uint16_t row_pixels = (uint16_t)(tile_width - tile_column);
            if (row_pixels > remaining) {
                row_pixels = remaining;
            }
            if (repeat) {
                for (uint16_t pixel = 0U; pixel < row_pixels; ++pixel) {
                    output[output_offset + (uint32_t)pixel * 2U] =
                        scratch[input];
                    output[output_offset + (uint32_t)pixel * 2U + 1U] =
                        scratch[input + 1U];
                }
            } else {
                memcpy(
                    &output[output_offset], &scratch[literal_offset],
                    (size_t)row_pixels * 2U);
                literal_offset += (uint32_t)row_pixels * 2U;
            }
            remaining = (uint16_t)(remaining - row_pixels);
            tile_column = (uint16_t)(tile_column + row_pixels);
            output_offset += (uint32_t)row_pixels * 2U;
            if (tile_column == tile_width &&
                (remaining != 0U || produced + run < decoded_pixels)) {
                tile_column = 0U;
                output_offset += (uint32_t)(EEPA_WIDTH - tile_width) * 2U;
            }
        }
        input += repeat ? 2U : (uint32_t)run * 2U;
        produced = (uint16_t)(produced + run);
    }
    if (produced != decoded_pixels) {
        return WALLPAPER_ANIMATION_RLE_INVALID;
    }
    if (!canonical_rle_matches(
            scratch, encoded_length, output, tile_index, tile_width,
            decoded_pixels)) {
        return WALLPAPER_ANIMATION_RLE_INVALID;
    }
    *cursor += EEPA_TILE_RECORD_HEADER_BYTES + encoded_length;
    *decoded_tile = tile_index;
    return WALLPAPER_ANIMATION_OK;
}

static wallpaper_animation_status_t decode_prefetched_tile(
    const uint8_t **cursor, const uint8_t *end,
    bool have_previous_tile, uint16_t previous_tile,
    uint16_t *decoded_tile, uint8_t *output)
{
    if (cursor == NULL || *cursor == NULL || end == NULL ||
        *cursor > end || (size_t)(end - *cursor) <
                            EEPA_TILE_RECORD_HEADER_BYTES) {
        return WALLPAPER_ANIMATION_TILE_INVALID;
    }
    const uint8_t *header = *cursor;
    const uint16_t tile_index = read_u16(header);
    const uint16_t decoded_pixels = read_u16(header + 4U);
    const uint16_t encoded_length = read_u16(header + 6U);
    if (tile_index >= WALLPAPER_ANIMATION_TILE_COUNT ||
        (have_previous_tile && tile_index <= previous_tile) ||
        header[2] != 1U || header[3] != 0U ||
        decoded_pixels != tile_pixel_count(tile_index) ||
        encoded_length == 0U ||
        (size_t)(end - header) <
            EEPA_TILE_RECORD_HEADER_BYTES + encoded_length) {
        return WALLPAPER_ANIMATION_TILE_INVALID;
    }
    const uint8_t *encoded = header + EEPA_TILE_RECORD_HEADER_BYTES;
    uint32_t input = 0U;
    uint16_t produced = 0U;
    const uint16_t tile_width =
        (tile_index % 30U) == 29U ? 2U : EEPA_TILE_WIDTH;
    uint16_t tile_column = 0U;
    uint32_t output_offset =
        (((uint32_t)(tile_index / 30U) * EEPA_TILE_HEIGHT) * EEPA_WIDTH +
         (uint32_t)(tile_index % 30U) * EEPA_TILE_WIDTH) * 2U;
    while (input < encoded_length) {
        const uint8_t control = encoded[input++];
        const uint16_t run =
            (uint16_t)((control & UINT8_C(0x7f)) + 1U);
        const bool repeat = (control & UINT8_C(0x80)) != 0U;
        if (produced > decoded_pixels || run > decoded_pixels - produced ||
            (!repeat && (uint32_t)encoded_length - input <
                            (uint32_t)run * 2U) ||
            (repeat && (uint32_t)encoded_length - input < 2U)) {
            return WALLPAPER_ANIMATION_RLE_INVALID;
        }
        uint16_t remaining = run;
        uint32_t literal_offset = input;
        while (remaining != 0U) {
            uint16_t row_pixels = (uint16_t)(tile_width - tile_column);
            if (row_pixels > remaining) {
                row_pixels = remaining;
            }
            if (repeat) {
                for (uint16_t pixel = 0U; pixel < row_pixels; ++pixel) {
                    output[output_offset + (uint32_t)pixel * 2U] =
                        encoded[input];
                    output[output_offset + (uint32_t)pixel * 2U + 1U] =
                        encoded[input + 1U];
                }
            } else {
                memcpy(
                    &output[output_offset], &encoded[literal_offset],
                    (size_t)row_pixels * 2U);
                literal_offset += (uint32_t)row_pixels * 2U;
            }
            remaining = (uint16_t)(remaining - row_pixels);
            tile_column = (uint16_t)(tile_column + row_pixels);
            output_offset += (uint32_t)row_pixels * 2U;
            if (tile_column == tile_width &&
                (remaining != 0U || produced + run < decoded_pixels)) {
                tile_column = 0U;
                output_offset += (uint32_t)(EEPA_WIDTH - tile_width) * 2U;
            }
        }
        input += repeat ? 2U : (uint32_t)run * 2U;
        produced = (uint16_t)(produced + run);
    }
    if (produced != decoded_pixels) {
        return WALLPAPER_ANIMATION_RLE_INVALID;
    }
    *cursor = encoded + encoded_length;
    *decoded_tile = tile_index;
    return WALLPAPER_ANIMATION_OK;
}

wallpaper_animation_status_t wallpaper_animation_decode_prefetched_frame(
    const wallpaper_animation_directory_t *directory,
    uint16_t frame_index, const uint8_t *record, size_t record_span_length,
    uint8_t *output, size_t output_length)
{
    /* Playback reaches this path only after the immutable EEPA blob passed the
     * repository/COMMIT validator.  Keep record bounds, ordering, padding and
     * decoded-frame CRC checks here, but avoid the validator's second
     * canonical-RLE pass on every presentation loop. */
    if (directory == NULL || record == NULL || output == NULL ||
        output_length < WALLPAPER_ANIMATION_FRAME_BYTES ||
        frame_index >= directory->header.frame_count ||
        directory->seal != directory_seal(directory)) {
        return WALLPAPER_ANIMATION_INVALID_ARGUMENT;
    }
    const wallpaper_animation_frame_t *frame = &directory->frames[frame_index];
    const uint32_t next_offset =
        frame_index + 1U < directory->header.frame_count
            ? directory->frames[frame_index + 1U].record_offset
            : directory->header.total_length;
    if (next_offset < frame->record_offset ||
        record_span_length != (size_t)(next_offset - frame->record_offset) ||
        frame->record_length > record_span_length) {
        return WALLPAPER_ANIMATION_FRAME_INVALID;
    }
    const uint8_t *cursor = record;
    const uint8_t *end = record + frame->record_length;
    uint16_t previous_tile = 0U;
    bool have_previous_tile = false;
    for (uint16_t index = 0U; index < frame->changed_tile_count; ++index) {
        uint16_t decoded_tile = 0U;
        const wallpaper_animation_status_t status =
            decode_prefetched_tile(
                &cursor, end, have_previous_tile, previous_tile,
                &decoded_tile, output);
        if (status != WALLPAPER_ANIMATION_OK) {
            return status;
        }
        previous_tile = decoded_tile;
        have_previous_tile = true;
    }
    if (cursor != end) {
        return WALLPAPER_ANIMATION_TILE_INVALID;
    }
    while (cursor < record + record_span_length) {
        if (*cursor++ != 0U) {
            return WALLPAPER_ANIMATION_DIRECTORY_INVALID;
        }
    }
    return crc32_iso_hdlc(output, WALLPAPER_ANIMATION_FRAME_BYTES) ==
                   frame->decoded_crc32
               ? WALLPAPER_ANIMATION_OK
               : WALLPAPER_ANIMATION_FRAME_CRC_MISMATCH;
}

wallpaper_animation_status_t wallpaper_animation_decode_frame_at(
    const wallpaper_animation_source_t *source,
    const wallpaper_animation_directory_t *directory,
    uint16_t frame_index, uint8_t *output,
    size_t output_length, uint8_t *scratch, size_t scratch_length)
{
    const wallpaper_animation_frame_t *frame;
    uint32_t cursor;
    uint32_t end;
    uint32_t padded_end;
    uint16_t previous_tile = 0U;
    bool have_previous_tile = false;
    uint16_t index;
    wallpaper_animation_status_t status;
    if (source == NULL || directory == NULL || output == NULL ||
        scratch == NULL || output_length < WALLPAPER_ANIMATION_FRAME_BYTES ||
        scratch_length < WALLPAPER_ANIMATION_TILE_SCRATCH_BYTES) {
        return WALLPAPER_ANIMATION_INVALID_ARGUMENT;
    }
    if (!directory_is_valid(source, directory) ||
        frame_index >= directory->header.frame_count) {
        return WALLPAPER_ANIMATION_FRAME_INVALID;
    }
    frame = &directory->frames[frame_index];
    cursor = frame->record_offset;
    end = frame->record_offset + frame->record_length;
    for (index = 0U; index < frame->changed_tile_count; ++index) {
        uint16_t decoded_tile;
        status = decode_tile(
            source, &cursor, end, have_previous_tile, previous_tile,
            &decoded_tile, output, scratch, scratch_length);
        if (status != WALLPAPER_ANIMATION_OK) {
            return status;
        }
        previous_tile = decoded_tile;
        have_previous_tile = true;
    }
    if (cursor != end) {
        return WALLPAPER_ANIMATION_TILE_INVALID;
    }
    padded_end = frame_index + 1U < directory->header.frame_count
                     ? directory->frames[frame_index + 1U].record_offset
                     : directory->header.total_length;
    while (cursor < padded_end) {
        uint8_t padding;
        status = read_exact(source, cursor, &padding, 1U);
        if (status != WALLPAPER_ANIMATION_OK) {
            return status;
        }
        if (padding != 0U) {
            return WALLPAPER_ANIMATION_DIRECTORY_INVALID;
        }
        ++cursor;
    }
    return crc32_iso_hdlc(output, WALLPAPER_ANIMATION_FRAME_BYTES) ==
                   frame->decoded_crc32
               ? WALLPAPER_ANIMATION_OK
               : WALLPAPER_ANIMATION_FRAME_CRC_MISMATCH;
}

wallpaper_animation_status_t wallpaper_animation_validate(
    const wallpaper_animation_source_t *source, uint8_t *frame,
    size_t frame_length, uint8_t *scratch, size_t scratch_length,
    uint16_t *validated_frame_count)
{
    wallpaper_animation_directory_t directory;
    uint16_t index;
    wallpaper_animation_status_t status;
    if (source == NULL || frame == NULL || scratch == NULL ||
        frame_length < WALLPAPER_ANIMATION_FRAME_BYTES ||
        scratch_length < WALLPAPER_ANIMATION_TILE_SCRATCH_BYTES) {
        return WALLPAPER_ANIMATION_INVALID_ARGUMENT;
    }
    status = wallpaper_animation_read_directory(source, &directory);
    if (status != WALLPAPER_ANIMATION_OK) {
        return status;
    }
    for (index = 0U; index < directory.header.frame_count; ++index) {
        status = wallpaper_animation_decode_frame_at(
            source, &directory, index, frame, frame_length, scratch,
            scratch_length);
        if (status != WALLPAPER_ANIMATION_OK) {
            return status;
        }
    }
    if (validated_frame_count != NULL) {
        *validated_frame_count = directory.header.frame_count;
    }
    return WALLPAPER_ANIMATION_OK;
}
