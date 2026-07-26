#pragma once

#include <stdbool.h>
#include <stdatomic.h>
#include <stdint.h>

typedef enum {
    WALLPAPER_IO_RESET_IDLE = 0,
    WALLPAPER_IO_RESET_QUEUED,
    WALLPAPER_IO_RESET_RUNNING,
    WALLPAPER_IO_RESET_COMPLETED,
} wallpaper_io_reset_state_t;

typedef enum {
    WALLPAPER_IO_RESET_STOP_NONE = 0,
    WALLPAPER_IO_RESET_STOP_CANCEL_QUEUED,
    WALLPAPER_IO_RESET_STOP_WAIT_RUNNING,
    WALLPAPER_IO_RESET_STOP_CONSUME_COMPLETED,
} wallpaper_io_reset_stop_disposition_t;

typedef struct {
    _Atomic uint_fast8_t state;
    _Atomic bool result;
} wallpaper_io_reset_guard_t;

void wallpaper_io_reset_guard_init(wallpaper_io_reset_guard_t *guard);
bool wallpaper_io_reset_guard_request(wallpaper_io_reset_guard_t *guard);
bool wallpaper_io_reset_guard_worker_begin(
    wallpaper_io_reset_guard_t *guard);
bool wallpaper_io_reset_guard_worker_complete(
    wallpaper_io_reset_guard_t *guard, bool result);
bool wallpaper_io_reset_guard_take_completed(
    wallpaper_io_reset_guard_t *guard, bool *result_out);
bool wallpaper_io_reset_guard_cancel_queued(
    wallpaper_io_reset_guard_t *guard);
wallpaper_io_reset_state_t wallpaper_io_reset_guard_state(
    const wallpaper_io_reset_guard_t *guard);
wallpaper_io_reset_stop_disposition_t
wallpaper_io_reset_guard_stop_disposition(
    const wallpaper_io_reset_guard_t *guard);
