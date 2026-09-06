#include "wallpaper_protocol.h"

#include <stdbool.h>
#include <string.h>

typedef struct {
    uint8_t version;
    wallpaper_opcode_t opcode;
    uint16_t payload_length;
    uint32_t transfer_id;
} decoded_header_t;

static uint16_t read_u16(const uint8_t *bytes)
{
    return (uint16_t)((uint16_t)bytes[0] |
                      ((uint16_t)bytes[1] << 8));
}

static uint32_t read_u32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] |
           ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) |
           ((uint32_t)bytes[3] << 24);
}

static void write_u16(uint8_t *bytes, uint16_t value)
{
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
}

static void write_u32(uint8_t *bytes, uint32_t value)
{
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
    bytes[2] = (uint8_t)(value >> 16);
    bytes[3] = (uint8_t)(value >> 24);
}

static bool checked_add_size(size_t left, size_t right, size_t *sum)
{
    if (left > SIZE_MAX - right) {
        return false;
    }
    *sum = left + right;
    return true;
}

static void write_u64(uint8_t *bytes, uint64_t value)
{
    for (unsigned index = 0U; index < 8U; ++index) {
        bytes[index] = (uint8_t)(value >> (index * 8U));
    }
}

static wallpaper_protocol_result_t inspect_common_header(
    const uint8_t *bytes, size_t length, wallpaper_frame_header_t *header)
{
    if (bytes == NULL || header == NULL) {
        return WALLPAPER_PROTOCOL_INVALID_ARGUMENT;
    }
    if (length < WALLPAPER_FRAME_HEADER_BYTES) {
        return WALLPAPER_PROTOCOL_TRUNCATED;
    }
    if (memcmp(bytes, "EEPW", 4U) != 0) {
        return WALLPAPER_PROTOCOL_INVALID_MAGIC;
    }
    *header = (wallpaper_frame_header_t){
        .version = bytes[4],
        .opcode = (wallpaper_opcode_t)bytes[5],
        .payload_length = read_u16(&bytes[6]),
        .transfer_id = read_u32(&bytes[8]),
    };
    return WALLPAPER_PROTOCOL_OK;
}

bool wallpaper_protocol_inspect_header(
    const uint8_t *bytes, size_t length, wallpaper_frame_header_t *output)
{
    wallpaper_frame_header_t decoded;
    if (output == NULL ||
        inspect_common_header(bytes, length, &decoded) !=
            WALLPAPER_PROTOCOL_OK) {
        return false;
    }
    *output = decoded;
    return true;
}

static wallpaper_protocol_result_t decode_header(
    const uint8_t *bytes, size_t length, decoded_header_t *header)
{
    if (header == NULL) {
        return WALLPAPER_PROTOCOL_INVALID_ARGUMENT;
    }
    wallpaper_frame_header_t common;
    const wallpaper_protocol_result_t common_result =
        inspect_common_header(bytes, length, &common);
    if (common_result != WALLPAPER_PROTOCOL_OK) {
        return common_result;
    }
    if (common.version != WALLPAPER_PROTOCOL_VERSION_V1 &&
        common.version != WALLPAPER_PROTOCOL_VERSION_V2) {
        return WALLPAPER_PROTOCOL_UNSUPPORTED_VERSION;
    }

    size_t expected_length;
    if (!checked_add_size(WALLPAPER_FRAME_HEADER_BYTES,
                          (size_t)common.payload_length, &expected_length)) {
        return WALLPAPER_PROTOCOL_INTEGER_OVERFLOW;
    }
    if (length < expected_length) {
        return WALLPAPER_PROTOCOL_TRUNCATED;
    }
    if (length != expected_length) {
        return WALLPAPER_PROTOCOL_INVALID_LENGTH;
    }

    header->version = common.version;
    header->opcode = common.opcode;
    header->payload_length = common.payload_length;
    header->transfer_id = common.transfer_id;
    return WALLPAPER_PROTOCOL_OK;
}

static bool is_valid_utf8(const uint8_t *bytes, size_t length)
{
    size_t offset = 0U;
    while (offset < length) {
        const uint8_t first = bytes[offset];
        size_t count;
        uint32_t codepoint;
        if (first <= 0x7fU) {
            ++offset;
            continue;
        }
        if (first >= 0xc2U && first <= 0xdfU) {
            count = 2U;
            codepoint = (uint32_t)(first & 0x1fU);
        } else if (first >= 0xe0U && first <= 0xefU) {
            count = 3U;
            codepoint = (uint32_t)(first & 0x0fU);
        } else if (first >= 0xf0U && first <= 0xf4U) {
            count = 4U;
            codepoint = (uint32_t)(first & 0x07U);
        } else {
            return false;
        }
        if (count > length - offset) {
            return false;
        }
        for (size_t index = 1U; index < count; ++index) {
            const uint8_t continuation = bytes[offset + index];
            if ((continuation & 0xc0U) != 0x80U) {
                return false;
            }
            codepoint = (codepoint << 6) | (uint32_t)(continuation & 0x3fU);
        }
        if ((count == 3U && codepoint < UINT32_C(0x800)) ||
            (count == 4U && codepoint < UINT32_C(0x10000)) ||
            (codepoint >= UINT32_C(0xd800) &&
             codepoint <= UINT32_C(0xdfff)) ||
            codepoint > UINT32_C(0x10ffff)) {
            return false;
        }
        offset += count;
    }
    return true;
}

wallpaper_protocol_result_t wallpaper_protocol_decode_control(
    const uint8_t *bytes, size_t length, wallpaper_control_frame_t *output)
{
    if (output == NULL) {
        return WALLPAPER_PROTOCOL_INVALID_ARGUMENT;
    }

    decoded_header_t header;
    const wallpaper_protocol_result_t result =
        decode_header(bytes, length, &header);
    if (result != WALLPAPER_PROTOCOL_OK) {
        return result;
    }
    if (header.opcode == WALLPAPER_OP_QUERY ||
        header.opcode == WALLPAPER_OP_COMMIT ||
        header.opcode == WALLPAPER_OP_ABORT) {
        if (header.payload_length != 0U) {
            return WALLPAPER_PROTOCOL_INVALID_LENGTH;
        }
        const wallpaper_control_frame_t decoded = {
            .version = header.version,
            .opcode = header.opcode,
            .transfer_id = header.transfer_id,
        };
        *output = decoded;
        return WALLPAPER_PROTOCOL_OK;
    }
    if (header.opcode != WALLPAPER_OP_BEGIN) {
        return WALLPAPER_PROTOCOL_INVALID_OPCODE;
    }

    const uint8_t *payload = &bytes[WALLPAPER_FRAME_HEADER_BYTES];
    wallpaper_control_frame_t decoded = {
        .version = header.version,
        .opcode = header.opcode,
        .transfer_id = header.transfer_id,
    };
    if (header.version == WALLPAPER_PROTOCOL_VERSION_V1) {
        if (header.payload_length < WALLPAPER_BEGIN_FIXED_PAYLOAD_BYTES) {
            return WALLPAPER_PROTOCOL_INVALID_LENGTH;
        }
        const uint8_t name_length = payload[7];
        if (name_length > WALLPAPER_NAME_MAX_BYTES ||
            header.payload_length != WALLPAPER_BEGIN_FIXED_PAYLOAD_BYTES +
                                         (uint16_t)name_length) {
            return WALLPAPER_PROTOCOL_INVALID_LENGTH;
        }
        if (read_u16(&payload[0]) != WALLPAPER_CANONICAL_WIDTH ||
            read_u16(&payload[2]) != WALLPAPER_CANONICAL_HEIGHT ||
            read_u16(&payload[4]) != WALLPAPER_CANONICAL_STRIDE ||
            payload[6] != WALLPAPER_PIXEL_FORMAT_RGB565_LE ||
            read_u32(&payload[8]) != WALLPAPER_CANONICAL_TOTAL_LENGTH) {
            return WALLPAPER_PROTOCOL_INVALID_FORMAT;
        }
        const uint8_t *name = &payload[WALLPAPER_BEGIN_FIXED_PAYLOAD_BYTES];
        if (!is_valid_utf8(name, name_length)) {
            return WALLPAPER_PROTOCOL_INVALID_UTF8;
        }
        decoded.body.begin.width = read_u16(&payload[0]);
        decoded.body.begin.height = read_u16(&payload[2]);
        decoded.body.begin.stride = read_u16(&payload[4]);
        decoded.body.begin.pixel_format = payload[6];
        decoded.body.begin.media_kind = WALLPAPER_PROTOCOL_MEDIA_STATIC;
        decoded.body.begin.total_length = read_u32(&payload[8]);
        decoded.body.begin.sha256 = &payload[12];
        decoded.body.begin.name.bytes = name;
        decoded.body.begin.name.length = name_length;
    } else {
        if (header.payload_length < WALLPAPER_V2_BEGIN_FIXED_PAYLOAD_BYTES) {
            return WALLPAPER_PROTOCOL_INVALID_LENGTH;
        }
        const uint8_t name_length = payload[6];
        if (name_length > WALLPAPER_NAME_MAX_BYTES ||
            header.payload_length != WALLPAPER_V2_BEGIN_FIXED_PAYLOAD_BYTES +
                                         (uint16_t)name_length) {
            return WALLPAPER_PROTOCOL_INVALID_LENGTH;
        }
        if (read_u16(&payload[0]) != WALLPAPER_CANONICAL_WIDTH ||
            read_u16(&payload[2]) != WALLPAPER_CANONICAL_HEIGHT ||
            payload[4] != WALLPAPER_PIXEL_FORMAT_RGB565_LE ||
            payload[5] != WALLPAPER_PROTOCOL_MEDIA_ANIMATION ||
            payload[14] != WALLPAPER_ANIMATION_PACKAGE_VERSION) {
            return WALLPAPER_PROTOCOL_INVALID_FORMAT;
        }
        if (payload[7] != 0U || payload[15] != 0U ||
            payload[20] != 0U || payload[21] != 0U ||
            read_u16(&payload[22]) != 0U) {
            return WALLPAPER_PROTOCOL_RESERVED_NONZERO;
        }
        const uint32_t total_length = read_u32(&payload[8]);
        const uint16_t frame_count = read_u16(&payload[12]);
        const uint32_t duration_ticks = read_u32(&payload[16]);
        if (total_length == 0U || total_length > WALLPAPER_ANIMATION_MAX_BYTES ||
            frame_count < 2U || frame_count > WALLPAPER_ANIMATION_MAX_FRAMES ||
            duration_ticks > WALLPAPER_ANIMATION_MAX_DURATION_TICKS) {
            return WALLPAPER_PROTOCOL_INVALID_LENGTH;
        }
        const uint32_t canonical_total_length =
            UINT32_C(64) + (uint32_t)frame_count * UINT32_C(16) +
            (uint32_t)frame_count * WALLPAPER_CANONICAL_TOTAL_LENGTH;
        if (total_length != canonical_total_length) {
            return WALLPAPER_PROTOCOL_INVALID_LENGTH;
        }
        const uint8_t *name =
            &payload[WALLPAPER_V2_BEGIN_FIXED_PAYLOAD_BYTES];
        if (!is_valid_utf8(name, name_length)) {
            return WALLPAPER_PROTOCOL_INVALID_UTF8;
        }
        decoded.body.begin.width = read_u16(&payload[0]);
        decoded.body.begin.height = read_u16(&payload[2]);
        decoded.body.begin.pixel_format = payload[4];
        decoded.body.begin.media_kind = (wallpaper_protocol_media_kind_t)payload[5];
        decoded.body.begin.total_length = total_length;
        decoded.body.begin.frame_count = frame_count;
        decoded.body.begin.package_version = payload[14];
        decoded.body.begin.total_duration_ticks = duration_ticks;
        decoded.body.begin.sha256 = &payload[24];
        decoded.body.begin.name.bytes = name;
        decoded.body.begin.name.length = name_length;
    }
    *output = decoded;
    return WALLPAPER_PROTOCOL_OK;
}

static uint32_t crc32_ieee(const uint8_t *bytes, size_t length)
{
    uint32_t crc = UINT32_MAX;
    for (size_t offset = 0U; offset < length; ++offset) {
        crc ^= bytes[offset];
        for (unsigned bit = 0U; bit < 8U; ++bit) {
            const uint32_t mask = (uint32_t)-(int32_t)(crc & 1U);
            crc = (crc >> 1) ^ (UINT32_C(0xedb88320) & mask);
        }
    }
    return ~crc;
}

size_t wallpaper_protocol_encode_storage_info(
    const wallpaper_storage_info_t *info,
    uint8_t *output, size_t capacity)
{
    if (info == NULL || output == NULL ||
        capacity < WALLPAPER_STORAGE_INFO_BYTES ||
        info->total_bytes > UINT32_MAX ||
        info->used_bytes > UINT32_MAX ||
        info->free_bytes > UINT32_MAX ||
        info->reclaimable_bytes > UINT32_MAX ||
        info->max_acceptable_bytes > UINT32_MAX ||
        info->reserve_bytes > UINT32_MAX ||
        info->staging_expected_bytes > UINT32_MAX ||
        info->committed_blob_bytes > UINT32_MAX ||
        info->reserve_bytes != WALLPAPER_STORAGE_INFO_RESERVE_BYTES ||
        info->custom_limit != WALLPAPER_STORAGE_INFO_CUSTOM_LIMIT ||
        info->custom_count > info->custom_limit) {
        return 0U;
    }
    uint8_t encoded[WALLPAPER_STORAGE_INFO_BYTES] = {0};
    memcpy(encoded, "EEPS", 4U);
    encoded[4] = 1U;
    encoded[5] =
        (uint8_t)((info->geometry_valid ? 0x01U : 0U) |
                  (info->reservation_active ? 0x02U : 0U) |
                  (info->cleanup_pending ? 0x04U : 0U));
    write_u16(&encoded[6], WALLPAPER_STORAGE_INFO_BYTES);
    write_u32(&encoded[8], (uint32_t)info->total_bytes);
    write_u32(&encoded[12], (uint32_t)info->used_bytes);
    write_u32(&encoded[16], (uint32_t)info->free_bytes);
    write_u32(&encoded[20], (uint32_t)info->reclaimable_bytes);
    write_u32(&encoded[24], (uint32_t)info->max_acceptable_bytes);
    write_u32(&encoded[28], (uint32_t)info->reserve_bytes);
    write_u32(&encoded[32], (uint32_t)info->staging_expected_bytes);
    write_u32(&encoded[36], (uint32_t)info->committed_blob_bytes);
    write_u64(&encoded[40], info->generation);
    write_u16(&encoded[48], info->custom_count);
    write_u16(&encoded[50], info->custom_limit);
    write_u32(&encoded[52], crc32_ieee(encoded, 52U));
    memcpy(output, encoded, sizeof(encoded));
    return sizeof(encoded);
}

size_t wallpaper_protocol_encode_capabilities(uint8_t *output, size_t capacity)
{
    if (output == NULL || capacity < WALLPAPER_CAPABILITIES_BYTES) {
        return 0U;
    }

    uint8_t encoded[WALLPAPER_CAPABILITIES_BYTES] = {0};
    memcpy(&encoded[0], "EEPC", 4U);
    encoded[4] = 1U;
    encoded[5] = 0x03U;
    encoded[6] = 0x03U;
    encoded[7] = WALLPAPER_PIXEL_FORMAT_RGB565_LE;
    write_u16(&encoded[8], WALLPAPER_CANONICAL_WIDTH);
    write_u16(&encoded[10], WALLPAPER_CANONICAL_HEIGHT);
    write_u32(&encoded[12], WALLPAPER_ANIMATION_MAX_BYTES);
    write_u16(&encoded[16], WALLPAPER_ANIMATION_MAX_FRAMES);
    write_u16(&encoded[18], 12U);
    write_u32(&encoded[20], WALLPAPER_ANIMATION_MAX_DURATION_TICKS);
    encoded[24] = 0U;
    encoded[25] = 0U;
    encoded[26] = WALLPAPER_ANIMATION_PACKAGE_VERSION;
    write_u32(&encoded[28], crc32_ieee(encoded, 28U));
    memcpy(output, encoded, sizeof(encoded));
    return sizeof(encoded);
}

wallpaper_protocol_result_t wallpaper_protocol_decode_data(
    const uint8_t *bytes, size_t length, wallpaper_data_frame_t *output)
{
    if (output == NULL) {
        return WALLPAPER_PROTOCOL_INVALID_ARGUMENT;
    }

    decoded_header_t header;
    const wallpaper_protocol_result_t result =
        decode_header(bytes, length, &header);
    if (result != WALLPAPER_PROTOCOL_OK) {
        return result;
    }
    if (header.opcode != WALLPAPER_OP_DATA) {
        return WALLPAPER_PROTOCOL_INVALID_OPCODE;
    }
    if (header.payload_length <= WALLPAPER_DATA_FIXED_PAYLOAD_BYTES) {
        return WALLPAPER_PROTOCOL_INVALID_LENGTH;
    }

    const uint8_t *payload = &bytes[WALLPAPER_FRAME_HEADER_BYTES];
    const uint32_t offset = read_u32(&payload[0]);
    const uint16_t data_length = read_u16(&payload[4]);
    if (data_length == 0U) {
        return WALLPAPER_PROTOCOL_INVALID_LENGTH;
    }
    const uint32_t described_payload_length =
        WALLPAPER_DATA_FIXED_PAYLOAD_BYTES + (uint32_t)data_length;
    if (described_payload_length > header.payload_length) {
        return WALLPAPER_PROTOCOL_TRUNCATED;
    }
    if (described_payload_length < header.payload_length) {
        return WALLPAPER_PROTOCOL_INVALID_LENGTH;
    }
    if (read_u16(&payload[6]) != 0U) {
        return WALLPAPER_PROTOCOL_RESERVED_NONZERO;
    }
    if ((uint32_t)data_length > UINT32_MAX - offset) {
        return WALLPAPER_PROTOCOL_INTEGER_OVERFLOW;
    }
    const uint32_t maximum_length =
        header.version == WALLPAPER_PROTOCOL_VERSION_V1
            ? WALLPAPER_CANONICAL_TOTAL_LENGTH
            : WALLPAPER_ANIMATION_MAX_BYTES;
    if (offset + (uint32_t)data_length > maximum_length) {
        return WALLPAPER_PROTOCOL_INVALID_OFFSET;
    }

    const uint8_t *data = &payload[WALLPAPER_DATA_FIXED_PAYLOAD_BYTES];
    const uint32_t expected_crc = read_u32(&payload[8]);
    if (crc32_ieee(data, data_length) != expected_crc) {
        return WALLPAPER_PROTOCOL_CRC_MISMATCH;
    }

    const wallpaper_data_frame_t decoded = {
        .version = header.version,
        .transfer_id = header.transfer_id,
        .offset = offset,
        .crc32 = expected_crc,
        .data = {
            .bytes = data,
            .length = data_length,
        },
    };
    *output = decoded;
    return WALLPAPER_PROTOCOL_OK;
}

static bool is_status_opcode(wallpaper_opcode_t opcode)
{
    return opcode == WALLPAPER_OP_READY ||
           opcode == WALLPAPER_OP_ACCEPTED ||
           opcode == WALLPAPER_OP_PROGRESS ||
           opcode == WALLPAPER_OP_COMMITTED ||
           opcode == WALLPAPER_OP_ABORTED ||
           opcode == WALLPAPER_OP_ERROR;
}

static bool is_stable_error_code(wallpaper_error_code_t error_code,
                                 uint8_t version)
{
    const uint32_t numeric_code = (uint32_t)error_code;
    return numeric_code >= (uint32_t)WALLPAPER_ERROR_UNSUPPORTED_VERSION &&
           numeric_code <=
               (version == WALLPAPER_PROTOCOL_VERSION_V2
                    ? (uint32_t)WALLPAPER_ERROR_RESOURCE_LIMIT
                    : (uint32_t)WALLPAPER_ERROR_INTERNAL);
}

static bool is_defined_error_code(wallpaper_error_code_t error_code,
                                  uint8_t version)
{
    return error_code == WALLPAPER_ERROR_NONE ||
           is_stable_error_code(error_code, version);
}

static bool has_valid_status_semantics(
    const wallpaper_status_frame_t *status, uint8_t version)
{
    if (status->opcode == WALLPAPER_OP_READY) {
        return status->state == WALLPAPER_STATE_IDLE &&
               status->error_code == WALLPAPER_ERROR_NONE &&
               status->transfer_id == 0U &&
               status->next_offset == 0U &&
               status->logical_window == 0U &&
               status->item_id == 0U;
    }
    if (status->opcode == WALLPAPER_OP_ERROR) {
        return status->state == WALLPAPER_STATE_ERROR &&
               is_stable_error_code(status->error_code, version) &&
               status->item_id == 0U;
    }
    if (status->error_code != WALLPAPER_ERROR_NONE) {
        return false;
    }
    if (status->opcode == WALLPAPER_OP_ACCEPTED) {
        return status->state == WALLPAPER_STATE_RECEIVING &&
               status->item_id == 0U;
    }
    if (status->opcode == WALLPAPER_OP_PROGRESS) {
        return (status->state == WALLPAPER_STATE_RECEIVING ||
                status->state == WALLPAPER_STATE_VERIFYING) &&
               status->item_id == 0U;
    }
    if (status->opcode == WALLPAPER_OP_COMMITTED) {
        return status->state == WALLPAPER_STATE_COMMITTED &&
               status->repository_count != 0U && status->item_id != 0U;
    }
    return status->opcode == WALLPAPER_OP_ABORTED &&
           status->state == WALLPAPER_STATE_ABORTED &&
           status->item_id == 0U;
}

size_t wallpaper_protocol_encode_status(
    const wallpaper_status_frame_t *status, uint8_t *output, size_t capacity)
{
    const uint8_t version =
        status != NULL && status->version == 0U
            ? WALLPAPER_PROTOCOL_VERSION_V1
            : (status != NULL ? status->version : 0U);
    const uint32_t maximum_length =
        version == WALLPAPER_PROTOCOL_VERSION_V2
            ? WALLPAPER_ANIMATION_MAX_BYTES
            : WALLPAPER_CANONICAL_TOTAL_LENGTH;
    if (status == NULL || output == NULL ||
        capacity < WALLPAPER_STATUS_FRAME_BYTES ||
        (version != WALLPAPER_PROTOCOL_VERSION_V1 &&
         version != WALLPAPER_PROTOCOL_VERSION_V2) ||
        !is_status_opcode(status->opcode) ||
        status->state > WALLPAPER_STATE_ERROR ||
        !is_defined_error_code(status->error_code, version) ||
        status->next_offset > maximum_length ||
        status->repository_count > status->repository_capacity ||
        !has_valid_status_semantics(status, version)) {
        return 0U;
    }

    memcpy(&output[0], "EEPW", 4U);
    output[4] = version;
    output[5] = (uint8_t)status->opcode;
    write_u16(&output[6], WALLPAPER_STATUS_PAYLOAD_BYTES);
    write_u32(&output[8], status->transfer_id);
    output[12] = (uint8_t)status->state;
    output[13] = 0U;
    write_u16(&output[14], (uint16_t)status->error_code);
    write_u32(&output[16], status->next_offset);
    write_u16(&output[20], status->logical_window);
    write_u16(&output[22], status->repository_count);
    write_u16(&output[24], status->repository_capacity);
    write_u16(&output[26], 0U);
    write_u32(&output[28], status->item_id);
    return WALLPAPER_STATUS_FRAME_BYTES;
}
