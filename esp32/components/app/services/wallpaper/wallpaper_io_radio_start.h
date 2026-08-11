#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "wallpaper_owner_store.h"

typedef enum {
    WALLPAPER_IO_RADIO_START_OK = 0,
    WALLPAPER_IO_RADIO_START_STALE,
    WALLPAPER_IO_RADIO_START_STORAGE_ERROR,
    WALLPAPER_IO_RADIO_START_TRANSPORT_ERROR
} wallpaper_io_radio_start_result_t;

typedef struct {
    void *ctx;
    uint32_t (*random)(void *ctx);
    bool (*is_current)(void *ctx);
    void (*before_advertising)(void *ctx);
    bool (*start_advertising)(
        void *ctx, bool pairing, uint32_t passkey,
        uint64_t session_epoch);
    void (*stop_advertising)(void *ctx);
} wallpaper_io_radio_start_port_t;

typedef struct {
    bool pairing;
    uint32_t passkey;
} wallpaper_io_radio_start_output_t;

wallpaper_io_radio_start_result_t wallpaper_io_radio_start_execute(
    const wallpaper_owner_store_t *owner_store,
    const wallpaper_io_radio_start_port_t *port,
    uint64_t session_epoch,
    wallpaper_io_radio_start_output_t *output);
