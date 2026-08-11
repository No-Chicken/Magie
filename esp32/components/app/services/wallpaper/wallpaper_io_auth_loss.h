#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "wallpaper_transfer_service.h"

typedef struct {
    wallpaper_transfer_service_t *transfer;
    void (*publish_aborted)(
        void *ctx, const wallpaper_status_frame_t *status);
    void (*release_transfer_owner)(void *ctx);
    void (*refresh_storage_info)(void *ctx);
    void *ctx;
} wallpaper_io_auth_loss_port_t;

bool wallpaper_io_auth_loss_apply(
    const wallpaper_io_auth_loss_port_t *port,
    const uint8_t *identity, uint8_t identity_length);
