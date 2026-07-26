#include "wallpaper_io_shutdown_guard.h"

#include <stddef.h>

void wallpaper_io_shutdown_guard_init(
    wallpaper_io_shutdown_guard_t *guard)
{
    if (guard == NULL) {
        return;
    }
    atomic_init(&guard->stop_requested, false);
    atomic_init(&guard->worker_exited, false);
}

bool wallpaper_io_shutdown_guard_request_stop(
    wallpaper_io_shutdown_guard_t *guard, bool caller_is_worker)
{
    if (guard == NULL || caller_is_worker) {
        return false;
    }
    atomic_store_explicit(
        &guard->stop_requested, true, memory_order_release);
    return true;
}

bool wallpaper_io_shutdown_guard_stop_requested(
    const wallpaper_io_shutdown_guard_t *guard)
{
    return guard != NULL &&
           atomic_load_explicit(
               &guard->stop_requested, memory_order_acquire);
}

void wallpaper_io_shutdown_guard_mark_worker_exited(
    wallpaper_io_shutdown_guard_t *guard)
{
    if (guard == NULL) {
        return;
    }
    atomic_store_explicit(
        &guard->worker_exited, true, memory_order_release);
}

bool wallpaper_io_shutdown_guard_worker_exited(
    const wallpaper_io_shutdown_guard_t *guard)
{
    return guard != NULL &&
           atomic_load_explicit(
               &guard->worker_exited, memory_order_acquire);
}
