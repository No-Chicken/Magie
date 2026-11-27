#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Format 1 has one immutable little-endian permissions field at offset 40.
 * DATA fragments may split any byte of the field, including on BLE. */
typedef struct {
    uint32_t position, permissions;
    bool declared;
    uint32_t expected;
} svc_apps_install_header_t;

static inline bool svc_apps_install_header_feed(svc_apps_install_header_t *header,
                                                const uint8_t *src, uint32_t length) {
    for (uint32_t i = 0; i < length && header->position < 44; ++i, ++header->position) {
        if (header->position >= 40)
            header->permissions |= (uint32_t)src[i] << (8 * (header->position - 40));
    }
    return header->position < 44 || !header->declared || header->expected == header->permissions;
}
