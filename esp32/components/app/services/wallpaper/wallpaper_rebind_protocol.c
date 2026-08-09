#include "wallpaper_rebind_protocol.h"

#include <string.h>

#define WALLPAPER_REBIND_VERSION 1U
#define WALLPAPER_REBIND_REQUEST_PAYLOAD_BYTES 16U
#define WALLPAPER_REBIND_STATUS_PAYLOAD_BYTES 20U
#define WALLPAPER_REBIND_MAX_REMAINING_SECONDS 30U

static uint16_t read_u16(const uint8_t *bytes)
{
    return (uint16_t)((uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8));
}

static uint32_t read_u32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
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

static bool nonce_is_zero(const uint8_t nonce[WALLPAPER_REBIND_NONCE_BYTES])
{
    for (size_t index = 0U; index < WALLPAPER_REBIND_NONCE_BYTES; ++index) {
        if (nonce[index] != 0U) {
            return false;
        }
    }
    return true;
}

static bool is_valid_opcode(uint8_t opcode)
{
    return opcode == WALLPAPER_REBIND_OPCODE_REQUEST ||
           opcode == WALLPAPER_REBIND_OPCODE_CANCEL;
}

static bool is_valid_state(wallpaper_rebind_state_t state)
{
    return state >= WALLPAPER_REBIND_STATE_IDLE &&
           state <= WALLPAPER_REBIND_STATE_ERROR;
}

static bool is_valid_error(wallpaper_rebind_error_t error)
{
    return error >= WALLPAPER_REBIND_ERROR_NONE &&
           error <= WALLPAPER_REBIND_ERROR_INTERNAL;
}

wallpaper_rebind_error_t wallpaper_rebind_decode_request(
    const uint8_t *bytes, size_t length, wallpaper_rebind_request_t *request)
{
    if (bytes == NULL || request == NULL || length != WALLPAPER_REBIND_REQUEST_BYTES) {
        return WALLPAPER_REBIND_ERROR_BAD_FORMAT;
    }
    if (memcmp(bytes, "EEPR", 4U) != 0) {
        return WALLPAPER_REBIND_ERROR_BAD_FORMAT;
    }
    if (bytes[4] != WALLPAPER_REBIND_VERSION) {
        return WALLPAPER_REBIND_ERROR_UNSUPPORTED_VERSION;
    }
    if (!is_valid_opcode(bytes[5]) ||
        read_u16(&bytes[6]) != WALLPAPER_REBIND_REQUEST_PAYLOAD_BYTES) {
        return WALLPAPER_REBIND_ERROR_BAD_FORMAT;
    }
    if (nonce_is_zero(&bytes[8])) {
        return WALLPAPER_REBIND_ERROR_INVALID_NONCE;
    }
    if (read_u32(&bytes[24]) != crc32_ieee(bytes, 24U)) {
        return WALLPAPER_REBIND_ERROR_BAD_CRC;
    }

    wallpaper_rebind_request_t decoded = {
        .opcode = (wallpaper_rebind_opcode_t)bytes[5],
        .nonce = {0},
    };
    memcpy(decoded.nonce, &bytes[8], sizeof(decoded.nonce));
    *request = decoded;
    return WALLPAPER_REBIND_ERROR_NONE;
}

bool wallpaper_rebind_encode_status(
    const wallpaper_rebind_status_t *status,
    uint8_t output[WALLPAPER_REBIND_STATUS_BYTES])
{
    if (status == NULL || output == NULL || !is_valid_state(status->state) ||
        !is_valid_error(status->error) ||
        status->remaining_seconds > WALLPAPER_REBIND_MAX_REMAINING_SECONDS) {
        return false;
    }

    uint8_t encoded[WALLPAPER_REBIND_STATUS_BYTES] = {0};
    memcpy(encoded, "EEPR", 4U);
    encoded[4] = WALLPAPER_REBIND_VERSION;
    encoded[5] = (uint8_t)status->state;
    write_u16(&encoded[6], WALLPAPER_REBIND_STATUS_PAYLOAD_BYTES);
    memcpy(&encoded[8], status->nonce, sizeof(status->nonce));
    write_u16(&encoded[24], (uint16_t)status->error);
    write_u16(&encoded[26], status->remaining_seconds);
    write_u32(&encoded[28], crc32_ieee(encoded, 28U));
    memcpy(output, encoded, sizeof(encoded));
    return true;
}
