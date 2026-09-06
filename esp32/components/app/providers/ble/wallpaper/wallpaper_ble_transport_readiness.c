#include "wallpaper_ble_transport_readiness.h"

#include <stddef.h>

enum {
    READINESS_HOST_READY = 1U << 0,
    READINESS_REQUESTED = 1U << 1,
    READINESS_START_CLAIMED = 1U << 2,
    READINESS_ACTIVE = 1U << 3,
    READINESS_START_PENDING = 1U << 4,
    READINESS_RETRY_USED = 1U << 5,
    READINESS_FAILED = 1U << 6,
    READINESS_RECOVERY_HELD = 1U << 7,
};

static uint64_t readiness_state(
    uint32_t generation, uint32_t flags)
{
    return ((uint64_t)generation << 32U) | flags;
}

static uint32_t state_generation(uint64_t state)
{
    return (uint32_t)(state >> 32U);
}

static uint32_t state_flags(uint64_t state)
{
    return (uint32_t)state;
}

void wallpaper_ble_transport_readiness_init(
    wallpaper_ble_transport_readiness_t *readiness)
{
    if (readiness != NULL) {
        atomic_init(&readiness->state, UINT64_C(0));
        atomic_init(&readiness->host_epoch, 0U);
    }
}

wallpaper_ble_advertising_result_t
wallpaper_ble_transport_readiness_status(
    const wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation)
{
    if (readiness == NULL || generation == 0U) {
        return WALLPAPER_BLE_ADVERTISING_FAILED;
    }
    const uint64_t state = atomic_load_explicit(
        &readiness->state, memory_order_acquire);
    if (state_generation(state) != generation) {
        return WALLPAPER_BLE_ADVERTISING_FAILED;
    }
    const uint32_t flags = state_flags(state);
    if ((flags & READINESS_ACTIVE) != 0U) {
        return WALLPAPER_BLE_ADVERTISING_ACTIVE;
    }
    if ((flags & READINESS_REQUESTED) != 0U) {
        return WALLPAPER_BLE_ADVERTISING_DEFERRED;
    }
    return WALLPAPER_BLE_ADVERTISING_FAILED;
}

wallpaper_ble_advertising_result_t
wallpaper_ble_transport_readiness_request(
    wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation)
{
    if (readiness == NULL || generation == 0U) {
        return WALLPAPER_BLE_ADVERTISING_FAILED;
    }
    uint64_t state = atomic_load_explicit(
        &readiness->state, memory_order_acquire);
    for (;;) {
        const uint32_t flags = state_flags(state);
        if (state_generation(state) == generation) {
            const wallpaper_ble_advertising_result_t status =
                wallpaper_ble_transport_readiness_status(
                    readiness, generation);
            if (status != WALLPAPER_BLE_ADVERTISING_FAILED ||
                (flags & READINESS_FAILED) != 0U) {
                return status;
            }
        }
        if ((flags & (READINESS_REQUESTED |
                      READINESS_START_CLAIMED |
                      READINESS_ACTIVE |
                      READINESS_RECOVERY_HELD)) != 0U) {
            return WALLPAPER_BLE_ADVERTISING_FAILED;
        }
        const uint64_t desired = readiness_state(
            generation,
            (flags & READINESS_HOST_READY) |
                READINESS_REQUESTED);
        if (atomic_compare_exchange_weak_explicit(
                &readiness->state, &state, desired,
                memory_order_acq_rel, memory_order_acquire)) {
            return WALLPAPER_BLE_ADVERTISING_DEFERRED;
        }
    }
}

static bool clear_flags(
    wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation, uint32_t flags_to_clear)
{
    if (readiness == NULL || generation == 0U) {
        return false;
    }
    uint64_t state = atomic_load_explicit(
        &readiness->state, memory_order_acquire);
    for (;;) {
        if (state_generation(state) != generation) {
            return false;
        }
        const uint64_t desired =
            state & ~((uint64_t)flags_to_clear);
        if (desired == state) {
            return true;
        }
        if (atomic_compare_exchange_weak_explicit(
                &readiness->state, &state, desired,
                memory_order_acq_rel, memory_order_acquire)) {
            return true;
        }
    }
}

bool wallpaper_ble_transport_readiness_cancel(
    wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation)
{
    return clear_flags(
        readiness, generation,
        READINESS_REQUESTED | READINESS_ACTIVE |
            READINESS_START_PENDING | READINESS_RETRY_USED |
            READINESS_FAILED);
}

bool wallpaper_ble_transport_readiness_inactive(
    wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation)
{
    return clear_flags(
        readiness, generation, READINESS_ACTIVE);
}

wallpaper_ble_recovery_hold_result_t
wallpaper_ble_transport_readiness_recovery_hold(
    wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation,
    bool *advertising_was_active)
{
    if (readiness == NULL || generation == 0U) {
        return WALLPAPER_BLE_RECOVERY_HOLD_FAILED;
    }
    uint64_t state = atomic_load_explicit(
        &readiness->state, memory_order_acquire);
    for (;;) {
        const bool exact_generation =
            state_generation(state) == generation;
        const bool was_active =
            (state_flags(state) & READINESS_ACTIVE) != 0U;
        const uint64_t desired =
            (state | READINESS_RECOVERY_HELD) &
            ~((uint64_t)READINESS_ACTIVE);
        if (desired == state || atomic_compare_exchange_weak_explicit(
                                    &readiness->state, &state,
                                    desired, memory_order_acq_rel,
                                    memory_order_acquire)) {
            if (advertising_was_active != NULL) {
                *advertising_was_active = was_active;
            }
            return exact_generation
                ? WALLPAPER_BLE_RECOVERY_HOLD_EXACT
                : WALLPAPER_BLE_RECOVERY_HOLD_FAIL_CLOSED;
        }
    }
}

bool wallpaper_ble_transport_readiness_recovery_release(
    wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation)
{
    return clear_flags(
        readiness, generation, READINESS_RECOVERY_HELD);
}

bool wallpaper_ble_transport_readiness_recovery_is_held(
    const wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation)
{
    if (readiness == NULL || generation == 0U) {
        return false;
    }
    const uint64_t state = atomic_load_explicit(
        &readiness->state, memory_order_acquire);
    return state_generation(state) == generation &&
           (state_flags(state) & READINESS_RECOVERY_HELD) != 0U;
}

bool wallpaper_ble_transport_readiness_start_is_claimed(
    const wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation)
{
    if (readiness == NULL || generation == 0U) {
        return false;
    }
    const uint64_t state = atomic_load_explicit(
        &readiness->state, memory_order_acquire);
    return state_generation(state) == generation &&
           (state_flags(state) & READINESS_START_CLAIMED) != 0U;
}

void wallpaper_ble_transport_readiness_host_reset(
    wallpaper_ble_transport_readiness_t *readiness)
{
    if (readiness == NULL) {
        return;
    }
    uint64_t state = atomic_load_explicit(
        &readiness->state, memory_order_acquire);
    for (;;) {
        const uint64_t desired = state &
            ~((uint64_t)(READINESS_HOST_READY |
                         READINESS_ACTIVE));
        if (desired == state || atomic_compare_exchange_weak_explicit(
                                    &readiness->state, &state,
                                    desired, memory_order_acq_rel,
                                    memory_order_acquire)) {
            break;
        }
    }
    (void)atomic_fetch_add_explicit(
        &readiness->host_epoch, 1U, memory_order_acq_rel);
}

static bool unclaim_after_abort(
    wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation)
{
    uint64_t state = atomic_load_explicit(
        &readiness->state, memory_order_acquire);
    for (;;) {
        if (state_generation(state) != generation) {
            return false;
        }
        const uint32_t flags = state_flags(state);
        const bool retry =
            (flags & (READINESS_HOST_READY |
                      READINESS_REQUESTED |
                      READINESS_START_PENDING)) ==
            (READINESS_HOST_READY |
             READINESS_REQUESTED |
             READINESS_START_PENDING);
        const uint64_t desired = state &
            ~((uint64_t)(READINESS_START_CLAIMED |
                         READINESS_START_PENDING));
        if (atomic_compare_exchange_weak_explicit(
                &readiness->state, &state, desired,
                memory_order_acq_rel, memory_order_acquire)) {
            return retry;
        }
    }
}

typedef enum {
    START_FAILURE_STALE,
    START_FAILURE_RETRY,
    START_FAILURE_FINAL,
} start_failure_result_t;

static start_failure_result_t finish_failed_start(
    wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation)
{
    uint64_t state = atomic_load_explicit(
        &readiness->state, memory_order_acquire);
    for (;;) {
        if (state_generation(state) != generation) {
            return START_FAILURE_STALE;
        }
        const uint32_t flags = state_flags(state);
        if ((flags & (READINESS_REQUESTED |
                      READINESS_START_CLAIMED)) !=
            (READINESS_REQUESTED |
             READINESS_START_CLAIMED)) {
            return START_FAILURE_STALE;
        }
        const bool final =
            (flags & READINESS_RETRY_USED) != 0U;
        const uint64_t desired = final
            ? readiness_state(
                  generation,
                  (flags & (READINESS_HOST_READY |
                            READINESS_RECOVERY_HELD)) |
                      READINESS_FAILED)
            : (state |
               READINESS_RETRY_USED) &
                  ~((uint64_t)(READINESS_START_CLAIMED |
                               READINESS_START_PENDING));
        if (atomic_compare_exchange_weak_explicit(
                &readiness->state, &state, desired,
                memory_order_acq_rel, memory_order_acquire)) {
            return final
                ? START_FAILURE_FINAL
                : START_FAILURE_RETRY;
        }
    }
}

wallpaper_ble_advertising_result_t
wallpaper_ble_transport_readiness_dispatch(
    wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation,
    wallpaper_ble_advertising_start_fn start,
    wallpaper_ble_advertising_abort_fn abort,
    wallpaper_ble_advertising_precommit_fn before_active_commit,
    void *ctx)
{
    if (readiness == NULL || generation == 0U ||
        start == NULL || abort == NULL ||
        before_active_commit == NULL) {
        return WALLPAPER_BLE_ADVERTISING_FAILED;
    }

    for (;;) {
        uint64_t state = atomic_load_explicit(
            &readiness->state, memory_order_acquire);
        const uint32_t flags = state_flags(state);
        if (state_generation(state) != generation ||
            (flags & READINESS_REQUESTED) == 0U) {
            return WALLPAPER_BLE_ADVERTISING_FAILED;
        }
        if ((flags & READINESS_ACTIVE) != 0U) {
            return WALLPAPER_BLE_ADVERTISING_ACTIVE;
        }
        if ((flags & (READINESS_HOST_READY |
                      READINESS_RECOVERY_HELD)) !=
            READINESS_HOST_READY) {
            return WALLPAPER_BLE_ADVERTISING_DEFERRED;
        }
        if ((flags & READINESS_START_CLAIMED) != 0U) {
            const uint64_t pending =
                state | READINESS_START_PENDING;
            if (pending == state ||
                atomic_compare_exchange_weak_explicit(
                    &readiness->state, &state, pending,
                    memory_order_acq_rel,
                    memory_order_acquire)) {
                return WALLPAPER_BLE_ADVERTISING_DEFERRED;
            }
            continue;
        }
        const uint64_t claimed =
            (state & ~((uint64_t)READINESS_START_PENDING)) |
            READINESS_START_CLAIMED;
        if (!atomic_compare_exchange_weak_explicit(
                &readiness->state, &state, claimed,
                memory_order_acq_rel, memory_order_acquire)) {
            continue;
        }

        const uint32_t host_epoch = atomic_load_explicit(
            &readiness->host_epoch, memory_order_acquire);
        state = atomic_load_explicit(
            &readiness->state, memory_order_acquire);
        if ((state_flags(state) &
             (READINESS_HOST_READY |
              READINESS_RECOVERY_HELD)) !=
            READINESS_HOST_READY) {
            if (unclaim_after_abort(readiness, generation)) {
                continue;
            }
            return WALLPAPER_BLE_ADVERTISING_DEFERRED;
        }

        const bool started = start(ctx, generation);
        bool accepted = started &&
            atomic_load_explicit(
                &readiness->host_epoch, memory_order_acquire) ==
                host_epoch;
        while (accepted) {
            state = atomic_load_explicit(
                &readiness->state, memory_order_acquire);
            const uint32_t current_flags = state_flags(state);
            if (state_generation(state) != generation ||
                (current_flags &
                 (READINESS_HOST_READY |
                  READINESS_REQUESTED |
                  READINESS_START_CLAIMED |
                  READINESS_RECOVERY_HELD)) !=
                    (READINESS_HOST_READY |
                     READINESS_REQUESTED |
                     READINESS_START_CLAIMED) ||
                atomic_load_explicit(
                    &readiness->host_epoch,
                    memory_order_acquire) != host_epoch) {
                accepted = false;
                break;
            }
            const uint64_t active =
                (state &
                 ~((uint64_t)(READINESS_START_CLAIMED |
                              READINESS_START_PENDING |
                              READINESS_RETRY_USED |
                              READINESS_FAILED))) |
                READINESS_ACTIVE;
            before_active_commit(ctx, generation);
            if (atomic_compare_exchange_weak_explicit(
                    &readiness->state, &state, active,
                    memory_order_acq_rel,
                    memory_order_acquire)) {
                return WALLPAPER_BLE_ADVERTISING_ACTIVE;
            }
        }

        if (started) {
            abort(ctx, generation);
            if (unclaim_after_abort(readiness, generation)) {
                continue;
            }
            return wallpaper_ble_transport_readiness_status(
                readiness, generation);
        }
        const start_failure_result_t failure =
            finish_failed_start(readiness, generation);
        if (failure == START_FAILURE_RETRY) {
            continue;
        }
        if (failure == START_FAILURE_STALE) {
            (void)unclaim_after_abort(
                readiness, generation);
        }
        return WALLPAPER_BLE_ADVERTISING_FAILED;
    }
}

wallpaper_ble_advertising_result_t
wallpaper_ble_transport_readiness_open(
    wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation,
    wallpaper_ble_advertising_start_fn start,
    wallpaper_ble_advertising_abort_fn abort,
    wallpaper_ble_advertising_precommit_fn before_active_commit,
    void *ctx)
{
    const wallpaper_ble_advertising_result_t requested =
        wallpaper_ble_transport_readiness_request(
            readiness, generation);
    if (requested == WALLPAPER_BLE_ADVERTISING_FAILED) {
        return requested;
    }
    return wallpaper_ble_transport_readiness_dispatch(
        readiness, generation, start, abort,
        before_active_commit, ctx);
}

wallpaper_ble_advertising_result_t
wallpaper_ble_transport_readiness_host_sync(
    wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation,
    wallpaper_ble_advertising_start_fn start,
    wallpaper_ble_advertising_abort_fn abort,
    wallpaper_ble_advertising_precommit_fn before_active_commit,
    void *ctx)
{
    if (readiness == NULL) {
        return WALLPAPER_BLE_ADVERTISING_FAILED;
    }
    uint64_t state = atomic_load_explicit(
        &readiness->state, memory_order_acquire);
    while ((state_flags(state) & READINESS_HOST_READY) == 0U &&
           !atomic_compare_exchange_weak_explicit(
               &readiness->state, &state,
               state | READINESS_HOST_READY,
               memory_order_acq_rel, memory_order_acquire)) {
    }
    if (generation == 0U) {
        return WALLPAPER_BLE_ADVERTISING_FAILED;
    }
    return wallpaper_ble_transport_readiness_dispatch(
        readiness, generation, start, abort,
        before_active_commit, ctx);
}
