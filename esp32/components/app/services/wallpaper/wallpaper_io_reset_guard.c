#include "wallpaper_io_reset_guard.h"

#include <stddef.h>

static bool transition(
    wallpaper_io_reset_guard_t *guard,
    wallpaper_io_reset_state_t from,
    wallpaper_io_reset_state_t to)
{
    uint_fast8_t expected = (uint_fast8_t)from;
    return atomic_compare_exchange_strong_explicit(
        &guard->state, &expected, (uint_fast8_t)to,
        memory_order_acq_rel, memory_order_acquire);
}

void wallpaper_io_reset_guard_init(wallpaper_io_reset_guard_t *guard)
{
    if (guard == NULL) {
        return;
    }
    atomic_init(&guard->result, false);
    atomic_init(&guard->state, WALLPAPER_IO_RESET_IDLE);
}

bool wallpaper_io_reset_guard_request(wallpaper_io_reset_guard_t *guard)
{
    return guard != NULL &&
           transition(
               guard, WALLPAPER_IO_RESET_IDLE,
               WALLPAPER_IO_RESET_QUEUED);
}

bool wallpaper_io_reset_guard_worker_begin(
    wallpaper_io_reset_guard_t *guard)
{
    return guard != NULL &&
           transition(
               guard, WALLPAPER_IO_RESET_QUEUED,
               WALLPAPER_IO_RESET_RUNNING);
}

bool wallpaper_io_reset_guard_worker_complete(
    wallpaper_io_reset_guard_t *guard, bool result)
{
    if (guard == NULL) {
        return false;
    }
    atomic_store_explicit(
        &guard->result, result, memory_order_relaxed);
    return transition(
        guard, WALLPAPER_IO_RESET_RUNNING,
        WALLPAPER_IO_RESET_COMPLETED);
}

bool wallpaper_io_reset_guard_take_completed(
    wallpaper_io_reset_guard_t *guard, bool *result_out)
{
    if (guard == NULL || result_out == NULL) {
        return false;
    }
    const bool result = atomic_load_explicit(
        &guard->result, memory_order_acquire);
    if (!transition(
            guard, WALLPAPER_IO_RESET_COMPLETED,
            WALLPAPER_IO_RESET_IDLE)) {
        return false;
    }
    *result_out = result;
    return true;
}

bool wallpaper_io_reset_guard_cancel_queued(
    wallpaper_io_reset_guard_t *guard)
{
    return guard != NULL &&
           transition(
               guard, WALLPAPER_IO_RESET_QUEUED,
               WALLPAPER_IO_RESET_IDLE);
}

wallpaper_io_reset_state_t wallpaper_io_reset_guard_state(
    const wallpaper_io_reset_guard_t *guard)
{
    if (guard == NULL) {
        return WALLPAPER_IO_RESET_IDLE;
    }
    return (wallpaper_io_reset_state_t)atomic_load_explicit(
        &guard->state, memory_order_acquire);
}

wallpaper_io_reset_stop_disposition_t
wallpaper_io_reset_guard_stop_disposition(
    const wallpaper_io_reset_guard_t *guard)
{
    switch (wallpaper_io_reset_guard_state(guard)) {
        case WALLPAPER_IO_RESET_QUEUED:
            return WALLPAPER_IO_RESET_STOP_CANCEL_QUEUED;
        case WALLPAPER_IO_RESET_RUNNING:
            return WALLPAPER_IO_RESET_STOP_WAIT_RUNNING;
        case WALLPAPER_IO_RESET_COMPLETED:
            return WALLPAPER_IO_RESET_STOP_CONSUME_COMPLETED;
        case WALLPAPER_IO_RESET_IDLE:
        default:
            return WALLPAPER_IO_RESET_STOP_NONE;
    }
}
