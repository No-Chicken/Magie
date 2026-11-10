/* Optional application payloads. Called only for verified, active sessions. */
#pragma once
#include "acc_frame.h"
#include "acc_msg.h"

#define ACC_VENDOR_GAP_MS 20u

typedef void (*acc_vendor_receive_t)(void *ctx, uint8_t type, const uint8_t *payload, uint8_t len);

typedef struct {
    bool used;
    uint32_t last_ms;
} acc_vendor_limit_t;

static inline bool acc_vendor_type(uint32_t type) {
    return type >= ACC_MSG_VENDOR_FIRST && type <= ACC_MSG_VENDOR_LAST;
}

static inline bool acc_vendor_allow(acc_vendor_limit_t *limit, uint32_t now) {
    if (limit->used && now-limit->last_ms < ACC_VENDOR_GAP_MS) return false;
    limit->used = true;
    limit->last_ms = now;
    return true;
}
