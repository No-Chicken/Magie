#ifndef EEBADGE_WALLPAPER_REBIND_PROTOCOL_H
#define EEBADGE_WALLPAPER_REBIND_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WALLPAPER_REBIND_REQUEST_BYTES 28U
#define WALLPAPER_REBIND_STATUS_BYTES 32U
#define WALLPAPER_REBIND_NONCE_BYTES 16U
#define WALLPAPER_REBIND_WINDOW_MS 30000U

typedef enum {
    WALLPAPER_REBIND_OPCODE_REQUEST = 1,
    WALLPAPER_REBIND_OPCODE_CANCEL = 2,
} wallpaper_rebind_opcode_t;

typedef enum {
    WALLPAPER_REBIND_STATE_IDLE = 0,
    WALLPAPER_REBIND_STATE_ARMED = 1,
    WALLPAPER_REBIND_STATE_BUSY = 2,
    WALLPAPER_REBIND_STATE_SUCCEEDED = 3,
    WALLPAPER_REBIND_STATE_EXPIRED = 4,
    WALLPAPER_REBIND_STATE_CANCELED = 5,
    WALLPAPER_REBIND_STATE_ERROR = 6,
} wallpaper_rebind_state_t;

typedef enum {
    WALLPAPER_REBIND_ERROR_NONE = 0x0000,
    WALLPAPER_REBIND_ERROR_BAD_FORMAT = 0x0001,
    WALLPAPER_REBIND_ERROR_UNSUPPORTED_VERSION = 0x0002,
    WALLPAPER_REBIND_ERROR_BAD_CRC = 0x0003,
    WALLPAPER_REBIND_ERROR_INVALID_NONCE = 0x0004,
    WALLPAPER_REBIND_ERROR_BUSY = 0x0005,
    WALLPAPER_REBIND_ERROR_NOT_ARMED = 0x0006,
    WALLPAPER_REBIND_ERROR_EXPIRED = 0x0007,
    WALLPAPER_REBIND_ERROR_SECURITY_FAILED = 0x0008,
    WALLPAPER_REBIND_ERROR_PERSIST_FAILED = 0x0009,
    WALLPAPER_REBIND_ERROR_INTERNAL = 0x000a,
} wallpaper_rebind_error_t;

typedef struct {
    wallpaper_rebind_opcode_t opcode;
    uint8_t nonce[WALLPAPER_REBIND_NONCE_BYTES];
} wallpaper_rebind_request_t;

typedef struct {
    wallpaper_rebind_state_t state;
    wallpaper_rebind_error_t error;
    uint16_t remaining_seconds;
    uint8_t nonce[WALLPAPER_REBIND_NONCE_BYTES];
} wallpaper_rebind_status_t;

wallpaper_rebind_error_t wallpaper_rebind_decode_request(
    const uint8_t *bytes, size_t length,
    wallpaper_rebind_request_t *request);
bool wallpaper_rebind_encode_status(
    const wallpaper_rebind_status_t *status,
    uint8_t output[WALLPAPER_REBIND_STATUS_BYTES]);

#ifdef __cplusplus
}
#endif

#endif
