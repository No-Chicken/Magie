#include "wallpaper_ble_notify_guard.h"

#include <stddef.h>

#define NOTIFY_COUNT_MASK UINT32_C(0x1fffffff)
#define NOTIFY_PHASE_MASK UINT32_C(0xe0000000)
#define NOTIFY_PHASE_OPEN UINT32_C(0x00000000)
#define NOTIFY_PHASE_CLOSING UINT32_C(0x20000000)
#define NOTIFY_PHASE_DRAINING UINT32_C(0x40000000)
#define NOTIFY_PHASE_CLOSED UINT32_C(0x60000000)
#define NOTIFY_PHASE_SEALED UINT32_C(0x80000000)

static uint32_t phase(uint32_t state)
{
    return state & NOTIFY_PHASE_MASK;
}

void wallpaper_ble_notify_guard_init(
    wallpaper_ble_notify_guard_t *guard)
{
    if (guard == NULL) {
        return;
    }
    atomic_init(&guard->notify_in_flight, NOTIFY_PHASE_CLOSED);
    atomic_init(&guard->restart_pending, false);
}

bool wallpaper_ble_notify_guard_open(
    wallpaper_ble_notify_guard_t *guard)
{
    if (guard == NULL) {
        return false;
    }
    uint32_t state = atomic_load_explicit(
        &guard->notify_in_flight, memory_order_acquire);
    for (;;) {
        if (state == NOTIFY_PHASE_OPEN) {
            return true;
        }
        if (state != NOTIFY_PHASE_CLOSED &&
            state != NOTIFY_PHASE_SEALED) {
            return false;
        }
        if (atomic_compare_exchange_weak_explicit(
                &guard->notify_in_flight, &state,
                NOTIFY_PHASE_OPEN, memory_order_acq_rel,
                memory_order_acquire)) {
            atomic_store_explicit(
                &guard->restart_pending, false,
                memory_order_release);
            return true;
        }
    }
}

bool wallpaper_ble_notify_guard_acquire(
    wallpaper_ble_notify_guard_t *guard)
{
    if (guard == NULL) {
        return false;
    }
    uint32_t state = atomic_load_explicit(
        &guard->notify_in_flight, memory_order_acquire);
    for (;;) {
        const uint32_t count = state & NOTIFY_COUNT_MASK;
        if (phase(state) != NOTIFY_PHASE_OPEN ||
            count == NOTIFY_COUNT_MASK) {
            return false;
        }
        if (atomic_compare_exchange_weak_explicit(
                &guard->notify_in_flight, &state, state + 1U,
                memory_order_acq_rel, memory_order_acquire)) {
            return true;
        }
    }
}

bool wallpaper_ble_notify_guard_try_seal_idle(
    wallpaper_ble_notify_guard_t *guard)
{
    if (guard == NULL) {
        return false;
    }
    uint32_t expected = NOTIFY_PHASE_OPEN;
    if (atomic_compare_exchange_strong_explicit(
            &guard->notify_in_flight, &expected,
            NOTIFY_PHASE_SEALED, memory_order_acq_rel,
            memory_order_acquire)) {
        atomic_store_explicit(
            &guard->restart_pending, false,
            memory_order_release);
        return true;
    }
    return expected == NOTIFY_PHASE_SEALED;
}

bool wallpaper_ble_notify_guard_disconnect_begin(
    wallpaper_ble_notify_guard_t *guard)
{
    if (guard == NULL) {
        return false;
    }
    uint32_t state = atomic_load_explicit(
        &guard->notify_in_flight, memory_order_acquire);
    for (;;) {
        if (phase(state) != NOTIFY_PHASE_OPEN) {
            return false;
        }
        const uint32_t desired =
            NOTIFY_PHASE_CLOSING | (state & NOTIFY_COUNT_MASK);
        if (atomic_compare_exchange_weak_explicit(
                &guard->notify_in_flight, &state, desired,
                memory_order_acq_rel, memory_order_acquire)) {
            atomic_store_explicit(
                &guard->restart_pending, true,
                memory_order_release);
            if (phase(atomic_load_explicit(
                    &guard->notify_in_flight,
                    memory_order_acquire)) !=
                NOTIFY_PHASE_CLOSING) {
                atomic_store_explicit(
                    &guard->restart_pending, false,
                    memory_order_release);
            }
            return true;
        }
    }
}

bool wallpaper_ble_notify_guard_disconnect_finish(
    wallpaper_ble_notify_guard_t *guard)
{
    if (guard == NULL) {
        return false;
    }
    uint32_t state = atomic_load_explicit(
        &guard->notify_in_flight, memory_order_acquire);
    for (;;) {
        if (phase(state) != NOTIFY_PHASE_CLOSING) {
            return false;
        }
        const uint32_t count = state & NOTIFY_COUNT_MASK;
        const uint32_t desired = NOTIFY_PHASE_DRAINING | count;
        if (!atomic_compare_exchange_weak_explicit(
                &guard->notify_in_flight, &state, desired,
                memory_order_acq_rel, memory_order_acquire)) {
            continue;
        }
        if (count != 0U) {
            return false;
        }
        uint32_t draining = NOTIFY_PHASE_DRAINING;
        if (atomic_compare_exchange_strong_explicit(
                &guard->notify_in_flight, &draining,
                NOTIFY_PHASE_CLOSED, memory_order_acq_rel,
                memory_order_acquire)) {
            return atomic_exchange_explicit(
                &guard->restart_pending, false,
                memory_order_acq_rel);
        }
        return false;
    }
}

bool wallpaper_ble_notify_guard_release(
    wallpaper_ble_notify_guard_t *guard)
{
    if (guard == NULL) {
        return false;
    }
    uint32_t state = atomic_load_explicit(
        &guard->notify_in_flight, memory_order_acquire);
    for (;;) {
        const uint32_t count = state & NOTIFY_COUNT_MASK;
        if (count == 0U) {
            return false;
        }
        const uint32_t desired = state - 1U;
        if (!atomic_compare_exchange_weak_explicit(
                &guard->notify_in_flight, &state, desired,
                memory_order_acq_rel, memory_order_acquire)) {
            continue;
        }
        if (count != 1U ||
            phase(state) != NOTIFY_PHASE_DRAINING) {
            return false;
        }
        uint32_t draining = NOTIFY_PHASE_DRAINING;
        if (!atomic_compare_exchange_strong_explicit(
                &guard->notify_in_flight, &draining,
                NOTIFY_PHASE_CLOSED, memory_order_acq_rel,
                memory_order_acquire)) {
            return false;
        }
        return atomic_exchange_explicit(
            &guard->restart_pending, false,
            memory_order_acq_rel);
    }
}

void wallpaper_ble_notify_guard_close(
    wallpaper_ble_notify_guard_t *guard)
{
    if (guard == NULL) {
        return;
    }
    uint32_t state = atomic_load_explicit(
        &guard->notify_in_flight, memory_order_acquire);
    for (;;) {
        const uint32_t desired =
            NOTIFY_PHASE_CLOSED | (state & NOTIFY_COUNT_MASK);
        if (atomic_compare_exchange_weak_explicit(
                &guard->notify_in_flight, &state, desired,
                memory_order_acq_rel, memory_order_acquire)) {
            atomic_store_explicit(
                &guard->restart_pending, false,
                memory_order_release);
            return;
        }
    }
}

uint32_t wallpaper_ble_notify_guard_in_flight(
    const wallpaper_ble_notify_guard_t *guard)
{
    return guard == NULL
               ? 0U
               : atomic_load_explicit(
                     &guard->notify_in_flight,
                     memory_order_acquire) &
                     NOTIFY_COUNT_MASK;
}

int wallpaper_ble_host_deinit_attempt(
    bool *host_stopped,
    wallpaper_ble_host_lifecycle_fn stop_host,
    wallpaper_ble_host_lifecycle_fn deinit_host,
    void *ctx)
{
    if (host_stopped == NULL || stop_host == NULL ||
        deinit_host == NULL) {
        return -1;
    }
    if (!*host_stopped) {
        const int stop_error = stop_host(ctx);
        if (stop_error != 0) {
            return stop_error;
        }
        *host_stopped = true;
    }
    return deinit_host(ctx);
}
