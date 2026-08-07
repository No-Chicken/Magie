#include "eebadge/wallpaper_animation.h"

#include <stdbool.h>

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
    uint32_t crc = UINT32_C(0xffffffff);
    size_t index;
    for (index = 0U; index < length; ++index) {
        uint32_t bit;
        crc ^= bytes[index];
        for (bit = 0U; bit < 8U; ++bit) {
            crc = (crc >> 1U) ^
                  ((crc & 1U) != 0U ? UINT32_C(0xedb88320) : 0U);
        }
    }
    return ~crc;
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

static bool headers_match(const wallpaper_animation_header_t *left,
                          const wallpaper_animation_header_t *right)
{
    return left->frame_count == right->frame_count &&
           left->total_duration_ticks == right->total_duration_ticks &&
           left->payload_offset == right->payload_offset &&
           left->total_length == right->total_length;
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
    const wallpaper_animation_header_t *header)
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
        while (previous_end < frame.record_offset) {
            uint8_t padding;
            status = read_exact(source, previous_end, &padding, 1U);
            if (status != WALLPAPER_ANIMATION_OK) {
                return status;
            }
            if (padding != 0U) {
                return WALLPAPER_ANIMATION_DIRECTORY_INVALID;
            }
            ++previous_end;
        }
        previous_end = frame.record_offset + frame.record_length;
        duration_total += frame.duration_ticks;
        if (duration_total > EEPA_MAX_DURATION_TICKS) {
            return WALLPAPER_ANIMATION_DIRECTORY_INVALID;
        }
    }
    if (previous_end != header->total_length ||
        duration_total != header->total_duration_ticks) {
        return WALLPAPER_ANIMATION_DIRECTORY_INVALID;
    }
    return WALLPAPER_ANIMATION_OK;
}

static wallpaper_animation_status_t validate_record_layout(
    const wallpaper_animation_source_t *source,
    const wallpaper_animation_frame_t *frame)
{
    uint32_t cursor = frame->record_offset;
    uint32_t end = frame->record_offset + frame->record_length;
    uint16_t previous_tile = 0U;
    bool have_tile = false;
    uint16_t count;
    for (count = 0U; count < frame->changed_tile_count; ++count) {
        uint8_t tile_header[EEPA_TILE_RECORD_HEADER_BYTES];
        uint16_t tile_index;
        uint16_t encoded_length;
        wallpaper_animation_status_t status;
        if (cursor > end || end - cursor < EEPA_TILE_RECORD_HEADER_BYTES) {
            return WALLPAPER_ANIMATION_TILE_INVALID;
        }
        status = read_exact(source, cursor, tile_header, sizeof(tile_header));
        if (status != WALLPAPER_ANIMATION_OK) {
            return status;
        }
        tile_index = read_u16(tile_header);
        encoded_length = read_u16(tile_header + 6U);
        if (tile_index >= WALLPAPER_ANIMATION_TILE_COUNT ||
            (have_tile && tile_index <= previous_tile) || tile_header[2] != 1U ||
            tile_header[3] != 0U ||
            read_u16(tile_header + 4U) != tile_pixel_count(tile_index) ||
            encoded_length == 0U || encoded_length > WALLPAPER_ANIMATION_TILE_SCRATCH_BYTES ||
            encoded_length > end - cursor - EEPA_TILE_RECORD_HEADER_BYTES) {
            return WALLPAPER_ANIMATION_TILE_INVALID;
        }
        previous_tile = tile_index;
        have_tile = true;
        cursor += EEPA_TILE_RECORD_HEADER_BYTES + encoded_length;
    }
    return cursor == end ? WALLPAPER_ANIMATION_OK :
                           WALLPAPER_ANIMATION_TILE_INVALID;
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

wallpaper_animation_status_t wallpaper_animation_read_frame(
    const wallpaper_animation_source_t *source,
    const wallpaper_animation_header_t *header, uint16_t frame_index,
    wallpaper_animation_frame_t *frame)
{
    wallpaper_animation_header_t checked_header;
    wallpaper_animation_status_t status;
    if (source == NULL || header == NULL || frame == NULL) {
        return WALLPAPER_ANIMATION_INVALID_ARGUMENT;
    }
    status = wallpaper_animation_read_header(source, &checked_header);
    if (status != WALLPAPER_ANIMATION_OK) {
        return status;
    }
    if (!headers_match(header, &checked_header)) {
        return WALLPAPER_ANIMATION_HEADER_INVALID;
    }
    status = validate_directory(source, header);
    if (status != WALLPAPER_ANIMATION_OK) {
        return status;
    }
    status = read_directory_entry(source, header, frame_index, frame);
    if (status != WALLPAPER_ANIMATION_OK) {
        return status;
    }
    return validate_record_layout(source, frame);
}

static wallpaper_animation_status_t find_frame(
    const wallpaper_animation_source_t *source,
    const wallpaper_animation_header_t *header,
    const wallpaper_animation_frame_t *frame)
{
    uint16_t index;
    for (index = 0U; index < header->frame_count; ++index) {
        wallpaper_animation_frame_t candidate;
        wallpaper_animation_status_t status = wallpaper_animation_read_frame(
            source, header, index, &candidate);
        if (status != WALLPAPER_ANIMATION_OK) {
            return status;
        }
        if (candidate.record_offset == frame->record_offset &&
            candidate.record_length == frame->record_length &&
            candidate.duration_ticks == frame->duration_ticks &&
            candidate.flags == frame->flags &&
            candidate.changed_tile_count == frame->changed_tile_count &&
            candidate.decoded_crc32 == frame->decoded_crc32) {
            return WALLPAPER_ANIMATION_OK;
        }
    }
    return WALLPAPER_ANIMATION_FRAME_INVALID;
}

static wallpaper_animation_status_t decode_tile(
    const wallpaper_animation_source_t *source, uint32_t *cursor,
    uint32_t end, uint8_t *output, uint8_t *scratch, size_t scratch_length)
{
    uint8_t tile_header[EEPA_TILE_RECORD_HEADER_BYTES];
    uint16_t tile_index;
    uint16_t decoded_pixels;
    uint16_t encoded_length;
    uint16_t tile_width;
    uint32_t input = 0U;
    uint16_t produced = 0U;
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
    if (tile_index >= WALLPAPER_ANIMATION_TILE_COUNT || tile_header[2] != 1U ||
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
    while (input < encoded_length) {
        uint8_t control = scratch[input++];
        uint16_t run = (uint16_t)((control & UINT8_C(0x7f)) + 1U);
        bool repeat = (control & UINT8_C(0x80)) != 0U;
        uint16_t pixel_index;
        if (produced > decoded_pixels || run > decoded_pixels - produced ||
            (!repeat && (uint32_t)encoded_length - input < (uint32_t)run * 2U) ||
            (repeat && (uint32_t)encoded_length - input < 2U)) {
            return WALLPAPER_ANIMATION_RLE_INVALID;
        }
        for (pixel_index = 0U; pixel_index < run; ++pixel_index) {
            uint32_t output_offset = tile_frame_offset(
                tile_index, tile_width,
                (uint16_t)(produced + pixel_index));
            uint32_t pixel_offset = repeat ? input : input + (uint32_t)pixel_index * 2U;
            output[output_offset] = scratch[pixel_offset];
            output[output_offset + 1U] = scratch[pixel_offset + 1U];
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
    return WALLPAPER_ANIMATION_OK;
}

wallpaper_animation_status_t wallpaper_animation_decode_frame(
    const wallpaper_animation_source_t *source,
    const wallpaper_animation_header_t *header,
    const wallpaper_animation_frame_t *frame, uint8_t *output,
    size_t output_length, uint8_t *scratch, size_t scratch_length)
{
    uint32_t cursor;
    uint32_t end;
    uint16_t index;
    wallpaper_animation_status_t status;
    if (source == NULL || header == NULL || frame == NULL || output == NULL ||
        scratch == NULL || output_length < WALLPAPER_ANIMATION_FRAME_BYTES ||
        scratch_length < WALLPAPER_ANIMATION_TILE_SCRATCH_BYTES) {
        return WALLPAPER_ANIMATION_INVALID_ARGUMENT;
    }
    status = find_frame(source, header, frame);
    if (status != WALLPAPER_ANIMATION_OK) {
        return status;
    }
    cursor = frame->record_offset;
    end = frame->record_offset + frame->record_length;
    for (index = 0U; index < frame->changed_tile_count; ++index) {
        status = decode_tile(source, &cursor, end, output, scratch, scratch_length);
        if (status != WALLPAPER_ANIMATION_OK) {
            return status;
        }
    }
    if (cursor != end) {
        return WALLPAPER_ANIMATION_TILE_INVALID;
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
    wallpaper_animation_header_t header;
    uint16_t index;
    wallpaper_animation_status_t status;
    if (source == NULL || frame == NULL || scratch == NULL ||
        frame_length < WALLPAPER_ANIMATION_FRAME_BYTES ||
        scratch_length < WALLPAPER_ANIMATION_TILE_SCRATCH_BYTES) {
        return WALLPAPER_ANIMATION_INVALID_ARGUMENT;
    }
    status = wallpaper_animation_read_header(source, &header);
    if (status != WALLPAPER_ANIMATION_OK) {
        return status;
    }
    for (index = 0U; index < header.frame_count; ++index) {
        wallpaper_animation_frame_t frame_descriptor;
        status = wallpaper_animation_read_frame(source, &header, index,
                                                &frame_descriptor);
        if (status != WALLPAPER_ANIMATION_OK) {
            return status;
        }
        status = wallpaper_animation_decode_frame(
            source, &header, &frame_descriptor, frame, frame_length, scratch,
            scratch_length);
        if (status != WALLPAPER_ANIMATION_OK) {
            return status;
        }
    }
    if (validated_frame_count != NULL) {
        *validated_frame_count = header.frame_count;
    }
    return WALLPAPER_ANIMATION_OK;
}
