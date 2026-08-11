#ifndef EEBADGE_WALLPAPER_PROTOCOL_H
#define EEBADGE_WALLPAPER_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WALLPAPER_PROTOCOL_VERSION_V1 1U
#define WALLPAPER_PROTOCOL_VERSION_V2 2U
/* Kept for source compatibility with v1 callers. */
#define WALLPAPER_PROTOCOL_VERSION WALLPAPER_PROTOCOL_VERSION_V1
#define WALLPAPER_FRAME_HEADER_BYTES 12U
#define WALLPAPER_DATA_FIXED_PAYLOAD_BYTES 12U
#define WALLPAPER_STATUS_PAYLOAD_BYTES 20U
#define WALLPAPER_STATUS_FRAME_BYTES \
    (WALLPAPER_FRAME_HEADER_BYTES + WALLPAPER_STATUS_PAYLOAD_BYTES)
#define WALLPAPER_SHA256_BYTES 32U
#define WALLPAPER_NAME_MAX_BYTES 63U
#define WALLPAPER_BEGIN_FIXED_PAYLOAD_BYTES 44U
#define WALLPAPER_BEGIN_FRAME_MAX_BYTES \
    (WALLPAPER_FRAME_HEADER_BYTES + WALLPAPER_BEGIN_FIXED_PAYLOAD_BYTES + \
     WALLPAPER_NAME_MAX_BYTES)
#define WALLPAPER_V2_BEGIN_FIXED_PAYLOAD_BYTES 56U
#define WALLPAPER_V2_BEGIN_FRAME_MAX_BYTES \
    (WALLPAPER_FRAME_HEADER_BYTES + WALLPAPER_V2_BEGIN_FIXED_PAYLOAD_BYTES + \
     WALLPAPER_NAME_MAX_BYTES)
#define WALLPAPER_CAPABILITIES_BYTES 32U
#define WALLPAPER_STORAGE_INFO_BYTES 56U
#define WALLPAPER_STORAGE_INFO_RESERVE_BYTES UINT64_C(65536)
#define WALLPAPER_STORAGE_INFO_CUSTOM_LIMIT 8U

#define WALLPAPER_CANONICAL_WIDTH 466U
#define WALLPAPER_CANONICAL_HEIGHT 466U
#define WALLPAPER_CANONICAL_STRIDE 932U
#define WALLPAPER_CANONICAL_TOTAL_LENGTH UINT32_C(434312)
#define WALLPAPER_PIXEL_FORMAT_RGB565_LE 1U
#define WALLPAPER_ANIMATION_MAX_BYTES UINT32_C(5242880)
#define WALLPAPER_ANIMATION_MAX_FRAMES 120U
#define WALLPAPER_ANIMATION_MAX_DURATION_TICKS UINT32_C(12000)
#define WALLPAPER_ANIMATION_TILE_WIDTH 16U
#define WALLPAPER_ANIMATION_TILE_HEIGHT 16U
#define WALLPAPER_ANIMATION_PACKAGE_VERSION 1U
#define WALLPAPER_RESUME_LIMIT_SECONDS 300U

typedef enum {
    WALLPAPER_PROTOCOL_MEDIA_STATIC = 1,
    WALLPAPER_PROTOCOL_MEDIA_ANIMATION = 2
} wallpaper_protocol_media_kind_t;

typedef enum {
    WALLPAPER_OP_BEGIN = 0x01,
    WALLPAPER_OP_QUERY = 0x02,
    WALLPAPER_OP_COMMIT = 0x03,
    WALLPAPER_OP_ABORT = 0x04,
    WALLPAPER_OP_DATA = 0x05,
    WALLPAPER_OP_READY = 0x80,
    WALLPAPER_OP_ACCEPTED = 0x81,
    WALLPAPER_OP_PROGRESS = 0x82,
    WALLPAPER_OP_COMMITTED = 0x83,
    WALLPAPER_OP_ABORTED = 0x84,
    WALLPAPER_OP_ERROR = 0xFF
} wallpaper_opcode_t;

typedef enum {
    WALLPAPER_PROTOCOL_OK = 0,
    WALLPAPER_PROTOCOL_INVALID_ARGUMENT = 1,
    WALLPAPER_PROTOCOL_TRUNCATED = 2,
    WALLPAPER_PROTOCOL_INVALID_MAGIC = 3,
    WALLPAPER_PROTOCOL_UNSUPPORTED_VERSION = 4,
    WALLPAPER_PROTOCOL_INVALID_OPCODE = 5,
    WALLPAPER_PROTOCOL_INVALID_LENGTH = 6,
    WALLPAPER_PROTOCOL_RESERVED_NONZERO = 7,
    WALLPAPER_PROTOCOL_INVALID_FORMAT = 8,
    WALLPAPER_PROTOCOL_INVALID_UTF8 = 9,
    WALLPAPER_PROTOCOL_INTEGER_OVERFLOW = 10,
    WALLPAPER_PROTOCOL_INVALID_OFFSET = 11,
    WALLPAPER_PROTOCOL_CRC_MISMATCH = 12
} wallpaper_protocol_result_t;

typedef enum {
    WALLPAPER_ERROR_NONE = 0x0000,
    WALLPAPER_ERROR_UNSUPPORTED_VERSION = 0x0001,
    WALLPAPER_ERROR_NOT_OWNER = 0x0002,
    WALLPAPER_ERROR_AUTH_REQUIRED = 0x0003,
    WALLPAPER_ERROR_BUSY = 0x0004,
    WALLPAPER_ERROR_INVALID_FORMAT = 0x0005,
    WALLPAPER_ERROR_INVALID_LENGTH = 0x0006,
    WALLPAPER_ERROR_INVALID_OFFSET = 0x0007,
    WALLPAPER_ERROR_CHUNK_CRC_MISMATCH = 0x0008,
    WALLPAPER_ERROR_IMAGE_SHA_MISMATCH = 0x0009,
    WALLPAPER_ERROR_FLASH_FULL = 0x000A,
    WALLPAPER_ERROR_FLASH_IO = 0x000B,
    WALLPAPER_ERROR_TIMEOUT = 0x000C,
    WALLPAPER_ERROR_TRANSFER_NOT_FOUND = 0x000D,
    WALLPAPER_ERROR_INTERNAL = 0x000E,
    WALLPAPER_ERROR_UNSUPPORTED_MEDIA = 0x000F,
    WALLPAPER_ERROR_INVALID_ANIMATION = 0x0010,
    WALLPAPER_ERROR_RESOURCE_LIMIT = 0x0011
} wallpaper_error_code_t;

typedef enum {
    WALLPAPER_STATE_IDLE = 0,
    WALLPAPER_STATE_RECEIVING = 1,
    WALLPAPER_STATE_VERIFYING = 2,
    WALLPAPER_STATE_COMMITTED = 3,
    WALLPAPER_STATE_ABORTED = 4,
    WALLPAPER_STATE_ERROR = 5
} wallpaper_protocol_state_t;

typedef struct {
    const uint8_t *bytes;
    size_t length;
} wallpaper_byte_span_t;

typedef struct {
    uint16_t width;
    uint16_t height;
    uint16_t stride;
    uint8_t pixel_format;
    uint32_t total_length;
    const uint8_t *sha256;
    wallpaper_byte_span_t name;
    wallpaper_protocol_media_kind_t media_kind;
    uint16_t frame_count;
    uint8_t package_version;
    uint32_t total_duration_ticks;
    uint8_t tile_width;
    uint8_t tile_height;
} wallpaper_begin_frame_t;

typedef struct {
    wallpaper_opcode_t opcode;
    uint32_t transfer_id;
    union {
        wallpaper_begin_frame_t begin;
    } body;
    uint8_t version;
} wallpaper_control_frame_t;

typedef struct {
    uint8_t version;
    wallpaper_opcode_t opcode;
    uint16_t payload_length;
    uint32_t transfer_id;
} wallpaper_frame_header_t;

typedef struct {
    uint32_t transfer_id;
    uint32_t offset;
    uint32_t crc32;
    wallpaper_byte_span_t data;
    uint8_t version;
} wallpaper_data_frame_t;

typedef struct {
    wallpaper_opcode_t opcode;
    uint32_t transfer_id;
    wallpaper_protocol_state_t state;
    wallpaper_error_code_t error_code;
    uint32_t next_offset;
    uint16_t logical_window;
    uint16_t repository_count;
    uint16_t repository_capacity;
    uint32_t item_id;
    uint8_t version;
} wallpaper_status_frame_t;

typedef struct {
    uint64_t total_bytes;
    uint64_t used_bytes;
    uint64_t free_bytes;
    uint64_t reclaimable_bytes;
    uint64_t max_acceptable_bytes;
    uint64_t reserve_bytes;
    uint64_t staging_expected_bytes;
    uint64_t committed_blob_bytes;
    uint64_t generation;
    uint16_t custom_count;
    uint16_t custom_limit;
    bool geometry_valid;
    bool reservation_active;
    bool cleanup_pending;
} wallpaper_storage_info_t;

/*
 * Successful decodes return spans/pointers into bytes. The caller must keep
 * that input unchanged and alive while using them. Decode failure leaves
 * output unchanged. Encoding failure returns zero and leaves output unchanged.
 */
wallpaper_protocol_result_t wallpaper_protocol_decode_control(
    const uint8_t *bytes, size_t length, wallpaper_control_frame_t *output);

wallpaper_protocol_result_t wallpaper_protocol_decode_data(
    const uint8_t *bytes, size_t length, wallpaper_data_frame_t *output);

/*
 * Recognizes only the fixed common header. Payload shape and frame length are
 * deliberately not validated so decoder errors can retain wire identity.
 * Failure leaves output unchanged.
 */
bool wallpaper_protocol_inspect_header(
    const uint8_t *bytes, size_t length, wallpaper_frame_header_t *output);

size_t wallpaper_protocol_encode_status(
    const wallpaper_status_frame_t *status, uint8_t *output, size_t capacity);

size_t wallpaper_protocol_encode_capabilities(uint8_t *output, size_t capacity);
size_t wallpaper_protocol_encode_storage_info(
    const wallpaper_storage_info_t *info,
    uint8_t *output, size_t capacity);

#ifdef __cplusplus
}
#endif

#endif
