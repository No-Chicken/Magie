#pragma once

#include <stdbool.h>
#include <stdatomic.h>

typedef struct {
    _Atomic bool stop_requested;
    _Atomic bool worker_exited;
} wallpaper_io_shutdown_guard_t;

void wallpaper_io_shutdown_guard_init(
    wallpaper_io_shutdown_guard_t *guard);
bool wallpaper_io_shutdown_guard_request_stop(
    wallpaper_io_shutdown_guard_t *guard, bool caller_is_worker);
bool wallpaper_io_shutdown_guard_stop_requested(
    const wallpaper_io_shutdown_guard_t *guard);
void wallpaper_io_shutdown_guard_mark_worker_exited(
    wallpaper_io_shutdown_guard_t *guard);
bool wallpaper_io_shutdown_guard_worker_exited(
    const wallpaper_io_shutdown_guard_t *guard);
