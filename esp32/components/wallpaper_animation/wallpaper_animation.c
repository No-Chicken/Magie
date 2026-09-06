#include "eebadge/wallpaper_animation.h"

#include <string.h>

#define EEPA_HEADER_BYTES UINT32_C(64)
#define EEPA_DIRECTORY_ENTRY_BYTES UINT32_C(16)
#define EEPA_PIXEL_FORMAT_RGB565_LE UINT8_C(1)

static uint16_t read_u16(const uint8_t *bytes)
{
    return (uint16_t)((uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8U));
}

static uint32_t read_u32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8U) |
           ((uint32_t)bytes[2] << 16U) | ((uint32_t)bytes[3] << 24U);
}

static uint32_t crc32_iso_hdlc_update(uint32_t crc, const uint8_t *bytes,
                                      size_t length)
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
    for (size_t index = 0U; index < length; ++index) {
        crc ^= bytes[index];
        crc = (crc >> 4U) ^ nibble_table[crc & UINT32_C(0x0f)];
        crc = (crc >> 4U) ^ nibble_table[crc & UINT32_C(0x0f)];
    }
    return crc;
}

static uint32_t crc32_iso_hdlc(const uint8_t *bytes, size_t length)
{
    return ~crc32_iso_hdlc_update(UINT32_C(0xffffffff), bytes, length);
}

static uint32_t crc32_append_u8(uint32_t crc, uint8_t value)
{
    return crc32_iso_hdlc_update(crc, &value, sizeof(value));
}

static uint32_t crc32_append_u16(uint32_t crc, uint16_t value)
{
    const uint8_t bytes[2] = {
        (uint8_t)value,
        (uint8_t)(value >> 8U),
    };
    return crc32_iso_hdlc_update(crc, bytes, sizeof(bytes));
}

static uint32_t crc32_append_u32(uint32_t crc, uint32_t value)
{
    const uint8_t bytes[4] = {
        (uint8_t)value,
        (uint8_t)(value >> 8U),
        (uint8_t)(value >> 16U),
        (uint8_t)(value >> 24U),
    };
    return crc32_iso_hdlc_update(crc, bytes, sizeof(bytes));
}

static uint32_t canonical_payload_offset(uint16_t frames)
{
    return UINT32_C(64) + (uint32_t)frames * UINT32_C(16);
}

static uint32_t canonical_frame_offset(uint16_t frames, uint16_t index)
{
    return canonical_payload_offset(frames) +
           (uint32_t)index * WALLPAPER_ANIMATION_FRAME_BYTES;
}

static uint32_t canonical_total_length(uint16_t frames)
{
    return canonical_frame_offset(frames, frames);
}

static wallpaper_animation_status_t read_exact(
    const wallpaper_animation_source_t *source, uint32_t offset,
    uint8_t *bytes, size_t length)
{
    if (offset > source->length || length > (size_t)(source->length - offset) ||
        source->read_at(source->ctx, offset, bytes, length) != length) {
        return WALLPAPER_ANIMATION_READ_FAILED;
    }
    return WALLPAPER_ANIMATION_OK;
}

static uint32_t directory_seal(
    const wallpaper_animation_directory_t *directory)
{
    uint32_t crc = UINT32_C(0xffffffff);

    crc = crc32_append_u8(crc, directory->header.version);
    crc = crc32_append_u16(crc, directory->header.frame_count);
    crc = crc32_append_u32(crc, directory->header.total_duration_ticks);
    crc = crc32_append_u32(crc, directory->header.payload_offset);
    crc = crc32_append_u32(crc, directory->header.total_length);
    for (uint16_t index = 0U;
         index < directory->header.frame_count;
         ++index) {
        const wallpaper_animation_frame_t *frame = &directory->frames[index];
        crc = crc32_append_u32(crc, frame->offset);
        crc = crc32_append_u32(crc, frame->length);
        crc = crc32_append_u16(crc, frame->duration_ticks);
        crc = crc32_append_u32(crc, frame->crc32);
    }
    crc = crc32_append_u32(crc, directory->source_length);
    return ~crc;
}

wallpaper_animation_status_t wallpaper_animation_read_header(
    const wallpaper_animation_source_t *source,
    wallpaper_animation_header_t *header)
{
    uint8_t bytes[EEPA_HEADER_BYTES];
    uint16_t frame_count;
    uint32_t payload_offset;

    if (source == NULL || source->read_at == NULL || header == NULL) {
        return WALLPAPER_ANIMATION_INVALID_ARGUMENT;
    }
    if (source->length < EEPA_HEADER_BYTES ||
        source->length > WALLPAPER_ANIMATION_MAX_PACKAGE_BYTES) {
        return WALLPAPER_ANIMATION_LENGTH_INVALID;
    }
    if (read_exact(source, 0U, bytes, sizeof(bytes)) !=
        WALLPAPER_ANIMATION_OK) {
        return WALLPAPER_ANIMATION_READ_FAILED;
    }
    if (bytes[0] != 'E' || bytes[1] != 'E' || bytes[2] != 'P' ||
        bytes[3] != 'A') {
        return WALLPAPER_ANIMATION_HEADER_INVALID;
    }
    if (bytes[4] != WALLPAPER_ANIMATION_FORMAT_VERSION) {
        return WALLPAPER_ANIMATION_UNSUPPORTED_VERSION;
    }
    frame_count = read_u16(bytes + 12U);
    if (bytes[5] != EEPA_PIXEL_FORMAT_RGB565_LE ||
        read_u16(bytes + 8U) != WALLPAPER_ANIMATION_WIDTH ||
        read_u16(bytes + 10U) != WALLPAPER_ANIMATION_HEIGHT ||
        frame_count < WALLPAPER_ANIMATION_MIN_FRAMES ||
        frame_count > WALLPAPER_ANIMATION_MAX_FRAMES ||
        read_u16(bytes + 14U) != EEPA_DIRECTORY_ENTRY_BYTES ||
        read_u32(bytes + 20U) != EEPA_HEADER_BYTES ||
        read_u32(bytes + 32U) != WALLPAPER_ANIMATION_FRAME_BYTES ||
        read_u32(bytes + 16U) > WALLPAPER_ANIMATION_MAX_DURATION_TICKS) {
        return WALLPAPER_ANIMATION_HEADER_INVALID;
    }
    if (bytes[6] != 0U || bytes[7] != 0U) {
        return WALLPAPER_ANIMATION_RESERVED_NONZERO;
    }
    for (uint32_t index = 40U; index < EEPA_HEADER_BYTES; ++index) {
        if (bytes[index] != 0U) {
            return WALLPAPER_ANIMATION_RESERVED_NONZERO;
        }
    }
    if (read_u32(bytes + 36U) != crc32_iso_hdlc(bytes, 36U)) {
        return WALLPAPER_ANIMATION_HEADER_CRC_MISMATCH;
    }
    payload_offset = read_u32(bytes + 24U);
    if (read_u32(bytes + 28U) != source->length ||
        payload_offset != canonical_payload_offset(frame_count) ||
        read_u32(bytes + 28U) != canonical_total_length(frame_count)) {
        return WALLPAPER_ANIMATION_LENGTH_INVALID;
    }
    *header = (wallpaper_animation_header_t){
        .version = bytes[4],
        .frame_count = frame_count,
        .total_duration_ticks = read_u32(bytes + 16U),
        .payload_offset = payload_offset,
        .total_length = read_u32(bytes + 28U),
    };
    return WALLPAPER_ANIMATION_OK;
}

wallpaper_animation_status_t wallpaper_animation_read_directory(
    const wallpaper_animation_source_t *source,
    wallpaper_animation_directory_t *directory)
{
    wallpaper_animation_directory_t parsed;
    uint32_t total_duration = 0U;
    wallpaper_animation_status_t status;

    if (source == NULL || source->read_at == NULL || directory == NULL) {
        return WALLPAPER_ANIMATION_INVALID_ARGUMENT;
    }
    memset(&parsed, 0, sizeof(parsed));
    status = wallpaper_animation_read_header(source, &parsed.header);
    if (status != WALLPAPER_ANIMATION_OK) {
        return status;
    }
    for (uint16_t index = 0U; index < parsed.header.frame_count; ++index) {
        uint8_t bytes[EEPA_DIRECTORY_ENTRY_BYTES];
        const uint32_t entry_offset =
            EEPA_HEADER_BYTES + (uint32_t)index * EEPA_DIRECTORY_ENTRY_BYTES;
        wallpaper_animation_frame_t *frame = &parsed.frames[index];

        status = read_exact(source, entry_offset, bytes, sizeof(bytes));
        if (status != WALLPAPER_ANIMATION_OK) {
            return status;
        }
        if (read_u16(bytes + 10U) != 0U) {
            return WALLPAPER_ANIMATION_RESERVED_NONZERO;
        }
        *frame = (wallpaper_animation_frame_t){
            .offset = read_u32(bytes),
            .length = read_u32(bytes + 4U),
            .duration_ticks = read_u16(bytes + 8U),
            .crc32 = read_u32(bytes + 12U),
        };
        if (frame->offset != canonical_frame_offset(
                                 parsed.header.frame_count, index) ||
            frame->length != WALLPAPER_ANIMATION_FRAME_BYTES ||
            frame->duration_ticks < WALLPAPER_ANIMATION_MIN_FRAME_TICKS) {
            return WALLPAPER_ANIMATION_DIRECTORY_INVALID;
        }
        total_duration += frame->duration_ticks;
        if (total_duration > WALLPAPER_ANIMATION_MAX_DURATION_TICKS) {
            return WALLPAPER_ANIMATION_DIRECTORY_INVALID;
        }
    }
    if (total_duration != parsed.header.total_duration_ticks) {
        return WALLPAPER_ANIMATION_DIRECTORY_INVALID;
    }
    parsed.source_length = source->length;
    parsed.seal = directory_seal(&parsed);
    *directory = parsed;
    return WALLPAPER_ANIMATION_OK;
}

static int directory_is_valid(const wallpaper_animation_source_t *source,
                              const wallpaper_animation_directory_t *directory)
{
    return source != NULL && source->read_at != NULL && directory != NULL &&
           directory->source_length == source->length &&
           directory->header.total_length == source->length &&
           directory->header.frame_count >= WALLPAPER_ANIMATION_MIN_FRAMES &&
           directory->header.frame_count <= WALLPAPER_ANIMATION_MAX_FRAMES &&
           directory->seal == directory_seal(directory);
}

wallpaper_animation_status_t wallpaper_animation_read_frame(
    const wallpaper_animation_source_t *source,
    const wallpaper_animation_directory_t *directory,
    uint16_t frame_index, uint8_t *output, size_t output_length)
{
    const wallpaper_animation_frame_t *frame;
    wallpaper_animation_status_t status;

    if (source == NULL || source->read_at == NULL || directory == NULL ||
        output == NULL || output_length != WALLPAPER_ANIMATION_FRAME_BYTES ||
        frame_index >= WALLPAPER_ANIMATION_MAX_FRAMES ||
        (directory != NULL && frame_index >= directory->header.frame_count)) {
        return WALLPAPER_ANIMATION_INVALID_ARGUMENT;
    }
    if (!directory_is_valid(source, directory)) {
        return WALLPAPER_ANIMATION_FRAME_INVALID;
    }
    frame = &directory->frames[frame_index];
    status = read_exact(source, frame->offset, output,
                        WALLPAPER_ANIMATION_FRAME_BYTES);
    if (status != WALLPAPER_ANIMATION_OK) {
        return status;
    }
    if (crc32_iso_hdlc(output, WALLPAPER_ANIMATION_FRAME_BYTES) !=
        frame->crc32) {
        return WALLPAPER_ANIMATION_FRAME_CRC_MISMATCH;
    }
    return WALLPAPER_ANIMATION_OK;
}

wallpaper_animation_status_t wallpaper_animation_validate(
    const wallpaper_animation_source_t *source,
    uint8_t *frame, size_t frame_length,
    uint16_t *validated_frame_count)
{
    wallpaper_animation_directory_t directory;
    wallpaper_animation_status_t status;

    if (source == NULL || source->read_at == NULL || frame == NULL ||
        frame_length != WALLPAPER_ANIMATION_FRAME_BYTES) {
        return WALLPAPER_ANIMATION_INVALID_ARGUMENT;
    }
    if (validated_frame_count != NULL) {
        *validated_frame_count = 0U;
    }
    status = wallpaper_animation_read_directory(source, &directory);
    if (status != WALLPAPER_ANIMATION_OK) {
        return status;
    }
    for (uint16_t index = 0U; index < directory.header.frame_count; ++index) {
        status = wallpaper_animation_read_frame(
            source, &directory, index, frame, frame_length);
        if (status != WALLPAPER_ANIMATION_OK) {
            return status;
        }
    }
    if (validated_frame_count != NULL) {
        *validated_frame_count = directory.header.frame_count;
    }
    return WALLPAPER_ANIMATION_OK;
}
