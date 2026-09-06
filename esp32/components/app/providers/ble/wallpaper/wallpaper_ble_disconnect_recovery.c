#include "wallpaper_ble_disconnect_recovery.h"

#include <stddef.h>

wallpaper_ble_start_preflight_t
wallpaper_ble_transport_start_preflight(
    bool initialized, uint64_t active_session_epoch,
    bool recovery_held, uint64_t requested_session_epoch,
    bool pairing_enabled, uint32_t passkey)
{
    if (!initialized) {
        return WALLPAPER_BLE_START_PREFLIGHT_REJECTED;
    }
    if (active_session_epoch != 0U || recovery_held) {
        return WALLPAPER_BLE_START_PREFLIGHT_RETAINED;
    }
    if (requested_session_epoch == 0U ||
        (pairing_enabled && passkey > 999999U)) {
        return WALLPAPER_BLE_START_PREFLIGHT_REJECTED;
    }
    return WALLPAPER_BLE_START_PREFLIGHT_READY;
}

enum {
    RECOVERY_HELD = 1U << 0,
    RECOVERY_ACKNOWLEDGED = 1U << 1,
    RECOVERY_NOTIFICATION_FINISHED = 1U << 2,
    RECOVERY_CLAIMED = 1U << 3,
};

enum {
    STOP_CONNECT_COUNT_MASK = UINT32_C(0x0fffffff),
    STOP_CLOSED = UINT32_C(0x10000000),
    STOP_SEALED = UINT32_C(0x20000000),
    STOP_ADVERTISING_STOPPED = UINT32_C(0x40000000),
    STOP_REQUESTED = UINT32_C(0x80000000),
};

static uint64_t recovery_state(uint32_t generation, uint32_t flags)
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

static uint64_t delivery_state(
    uint32_t generation,
    wallpaper_ble_disconnect_delivery_state_t state)
{
    return ((uint64_t)generation << 32U) | (uint32_t)state;
}

void wallpaper_ble_disconnect_recovery_init(
    wallpaper_ble_disconnect_recovery_t *recovery)
{
    if (recovery != NULL) {
        atomic_init(&recovery->state, UINT64_C(0));
    }
}

bool wallpaper_ble_disconnect_recovery_hold(
    wallpaper_ble_disconnect_recovery_t *recovery,
    uint32_t generation)
{
    if (recovery == NULL || generation == 0U) {
        return false;
    }
    uint64_t expected = 0U;
    return atomic_compare_exchange_strong_explicit(
        &recovery->state, &expected,
        recovery_state(generation, RECOVERY_HELD),
        memory_order_acq_rel, memory_order_acquire);
}

bool wallpaper_ble_disconnect_recovery_is_held(
    const wallpaper_ble_disconnect_recovery_t *recovery)
{
    return recovery != NULL &&
           (state_flags(atomic_load_explicit(
                &recovery->state, memory_order_acquire)) &
            RECOVERY_HELD) != 0U;
}

uint32_t wallpaper_ble_disconnect_recovery_generation(
    const wallpaper_ble_disconnect_recovery_t *recovery)
{
    return recovery == NULL
               ? 0U
               : state_generation(atomic_load_explicit(
                     &recovery->state, memory_order_acquire));
}

static bool add_recovery_flag(
    wallpaper_ble_disconnect_recovery_t *recovery,
    uint32_t generation, uint32_t flag)
{
    if (recovery == NULL || generation == 0U) {
        return false;
    }
    uint64_t state = atomic_load_explicit(
        &recovery->state, memory_order_acquire);
    for (;;) {
        const uint32_t flags = state_flags(state);
        if (state_generation(state) != generation ||
            (flags & RECOVERY_HELD) == 0U) {
            return false;
        }
        const uint64_t desired = state | flag;
        if (desired == state) {
            return true;
        }
        if (atomic_compare_exchange_weak_explicit(
                &recovery->state, &state, desired,
                memory_order_acq_rel, memory_order_acquire)) {
            return true;
        }
    }
}

bool wallpaper_ble_disconnect_recovery_acknowledge(
    wallpaper_ble_disconnect_recovery_t *recovery,
    uint32_t generation)
{
    return add_recovery_flag(
        recovery, generation, RECOVERY_ACKNOWLEDGED);
}

bool wallpaper_ble_disconnect_recovery_notification_finished(
    wallpaper_ble_disconnect_recovery_t *recovery,
    uint32_t generation)
{
    return add_recovery_flag(
        recovery, generation, RECOVERY_NOTIFICATION_FINISHED);
}

bool wallpaper_ble_disconnect_recovery_try_claim(
    wallpaper_ble_disconnect_recovery_t *recovery,
    uint32_t generation)
{
    if (recovery == NULL || generation == 0U) {
        return false;
    }
    uint64_t expected = recovery_state(
        generation,
        RECOVERY_HELD | RECOVERY_ACKNOWLEDGED |
            RECOVERY_NOTIFICATION_FINISHED);
    return atomic_compare_exchange_strong_explicit(
        &recovery->state, &expected,
        expected | RECOVERY_CLAIMED,
        memory_order_acq_rel, memory_order_acquire);
}

bool wallpaper_ble_disconnect_recovery_retry(
    wallpaper_ble_disconnect_recovery_t *recovery,
    uint32_t generation)
{
    if (recovery == NULL || generation == 0U) {
        return false;
    }
    uint64_t expected = recovery_state(
        generation,
        RECOVERY_HELD | RECOVERY_ACKNOWLEDGED |
            RECOVERY_NOTIFICATION_FINISHED | RECOVERY_CLAIMED);
    return atomic_compare_exchange_strong_explicit(
        &recovery->state, &expected,
        expected & ~((uint64_t)RECOVERY_CLAIMED),
        memory_order_acq_rel, memory_order_acquire);
}

bool wallpaper_ble_disconnect_recovery_release(
    wallpaper_ble_disconnect_recovery_t *recovery,
    uint32_t generation)
{
    if (recovery == NULL || generation == 0U) {
        return false;
    }
    uint64_t expected = recovery_state(
        generation,
        RECOVERY_HELD | RECOVERY_ACKNOWLEDGED |
            RECOVERY_NOTIFICATION_FINISHED | RECOVERY_CLAIMED);
    return atomic_compare_exchange_strong_explicit(
        &recovery->state, &expected, UINT64_C(0),
        memory_order_acq_rel, memory_order_acquire);
}

bool wallpaper_ble_disconnect_recovery_complete(
    wallpaper_ble_disconnect_recovery_t *recovery,
    uint32_t generation,
    wallpaper_ble_disconnect_recovery_attempt_fn attempt,
    void *ctx)
{
    if (attempt == NULL ||
        !wallpaper_ble_disconnect_recovery_try_claim(
            recovery, generation)) {
        return false;
    }
    if (attempt(ctx, generation) &&
        wallpaper_ble_disconnect_recovery_release(
            recovery, generation)) {
        return true;
    }
    (void)wallpaper_ble_disconnect_recovery_retry(
        recovery, generation);
    return false;
}

void wallpaper_ble_disconnect_delivery_init(
    wallpaper_ble_disconnect_delivery_t *delivery)
{
    if (delivery != NULL) {
        atomic_init(&delivery->state, UINT64_C(0));
    }
}

bool wallpaper_ble_disconnect_delivery_begin(
    wallpaper_ble_disconnect_delivery_t *delivery,
    uint32_t generation)
{
    if (delivery == NULL || generation == 0U) {
        return false;
    }
    uint64_t expected = UINT64_C(0);
    return atomic_compare_exchange_strong_explicit(
        &delivery->state, &expected,
        delivery_state(
            generation,
            WALLPAPER_BLE_DISCONNECT_DELIVERY_ENQUEUE_IN_PROGRESS),
        memory_order_acq_rel, memory_order_acquire);
}

wallpaper_ble_disconnect_delivery_state_t
wallpaper_ble_disconnect_delivery_state(
    const wallpaper_ble_disconnect_delivery_t *delivery,
    uint32_t generation)
{
    if (delivery == NULL || generation == 0U) {
        return WALLPAPER_BLE_DISCONNECT_DELIVERY_EMPTY;
    }
    const uint64_t state = atomic_load_explicit(
        &delivery->state, memory_order_acquire);
    return state_generation(state) == generation
               ? (wallpaper_ble_disconnect_delivery_state_t)
                     state_flags(state)
               : WALLPAPER_BLE_DISCONNECT_DELIVERY_EMPTY;
}

bool wallpaper_ble_disconnect_delivery_producer_complete(
    wallpaper_ble_disconnect_delivery_t *delivery,
    uint32_t generation, bool queued)
{
    if (delivery == NULL || generation == 0U) {
        return false;
    }
    uint64_t state = atomic_load_explicit(
        &delivery->state, memory_order_acquire);
    for (;;) {
        if (state_generation(state) != generation) {
            return false;
        }
        const wallpaper_ble_disconnect_delivery_state_t current =
            (wallpaper_ble_disconnect_delivery_state_t)
                state_flags(state);
        if (current == WALLPAPER_BLE_DISCONNECT_DELIVERY_DELIVERED) {
            return true;
        }
        if (current !=
            WALLPAPER_BLE_DISCONNECT_DELIVERY_ENQUEUE_IN_PROGRESS) {
            return (queued &&
                    current ==
                        WALLPAPER_BLE_DISCONNECT_DELIVERY_QUEUED) ||
                (!queued &&
                 current ==
                     WALLPAPER_BLE_DISCONNECT_DELIVERY_PENDING);
        }
        const uint64_t desired = delivery_state(
            generation,
            queued ? WALLPAPER_BLE_DISCONNECT_DELIVERY_QUEUED
                   : WALLPAPER_BLE_DISCONNECT_DELIVERY_PENDING);
        if (atomic_compare_exchange_weak_explicit(
                &delivery->state, &state, desired,
                memory_order_acq_rel, memory_order_acquire)) {
            return true;
        }
    }
}

bool wallpaper_ble_disconnect_delivery_consume_queued(
    wallpaper_ble_disconnect_delivery_t *delivery,
    uint32_t generation)
{
    if (delivery == NULL || generation == 0U) {
        return false;
    }
    uint64_t state = atomic_load_explicit(
        &delivery->state, memory_order_acquire);
    for (;;) {
        if (state_generation(state) != generation) {
            return false;
        }
        const wallpaper_ble_disconnect_delivery_state_t current =
            (wallpaper_ble_disconnect_delivery_state_t)
                state_flags(state);
        if (current !=
                WALLPAPER_BLE_DISCONNECT_DELIVERY_ENQUEUE_IN_PROGRESS &&
            current != WALLPAPER_BLE_DISCONNECT_DELIVERY_QUEUED) {
            return false;
        }
        const uint64_t desired = delivery_state(
            generation,
            WALLPAPER_BLE_DISCONNECT_DELIVERY_DELIVERED);
        if (atomic_compare_exchange_weak_explicit(
                &delivery->state, &state, desired,
                memory_order_acq_rel, memory_order_acquire)) {
            return true;
        }
    }
}

bool wallpaper_ble_disconnect_delivery_take_pending(
    wallpaper_ble_disconnect_delivery_t *delivery,
    uint32_t generation)
{
    if (delivery == NULL || generation == 0U) {
        return false;
    }
    uint64_t expected = delivery_state(
        generation, WALLPAPER_BLE_DISCONNECT_DELIVERY_PENDING);
    return atomic_compare_exchange_strong_explicit(
        &delivery->state, &expected,
        delivery_state(
            generation,
            WALLPAPER_BLE_DISCONNECT_DELIVERY_DELIVERED),
        memory_order_acq_rel, memory_order_acquire);
}

bool wallpaper_ble_disconnect_delivery_clear(
    wallpaper_ble_disconnect_delivery_t *delivery,
    uint32_t generation)
{
    if (delivery == NULL || generation == 0U) {
        return false;
    }
    uint64_t state = atomic_load_explicit(
        &delivery->state, memory_order_acquire);
    while (state_generation(state) == generation) {
        if (atomic_compare_exchange_weak_explicit(
                &delivery->state, &state, UINT64_C(0),
                memory_order_acq_rel, memory_order_acquire)) {
            return true;
        }
    }
    return false;
}

void wallpaper_ble_stop_quiescence_init(
    wallpaper_ble_stop_quiescence_t *quiescence)
{
    if (quiescence != NULL) {
        atomic_init(&quiescence->state, UINT64_C(0));
    }
}

bool wallpaper_ble_stop_quiescence_begin(
    wallpaper_ble_stop_quiescence_t *quiescence,
    uint32_t generation)
{
    if (quiescence == NULL || generation == 0U) {
        return false;
    }
    uint64_t state = atomic_load_explicit(
        &quiescence->state, memory_order_acquire);
    for (;;) {
        const uint32_t flags = state_flags(state);
        if (state_generation(state) == generation) {
            return (flags & (STOP_REQUESTED | STOP_SEALED |
                             STOP_CLOSED)) == 0U;
        }
        if (state != UINT64_C(0) && (flags & STOP_CLOSED) == 0U) {
            return false;
        }
        if (atomic_compare_exchange_weak_explicit(
                &quiescence->state, &state,
                recovery_state(generation, 0U),
                memory_order_acq_rel, memory_order_acquire)) {
            return true;
        }
    }
}

static bool add_stop_flag(
    wallpaper_ble_stop_quiescence_t *quiescence,
    uint32_t generation, uint32_t flag, uint32_t required)
{
    if (quiescence == NULL || generation == 0U) {
        return false;
    }
    uint64_t state = atomic_load_explicit(
        &quiescence->state, memory_order_acquire);
    for (;;) {
        const uint32_t flags = state_flags(state);
        if (state_generation(state) != generation ||
            (flags & required) != required ||
            (flags & (STOP_SEALED | STOP_CLOSED)) != 0U) {
            return false;
        }
        const uint64_t desired = state | flag;
        if (desired == state || atomic_compare_exchange_weak_explicit(
                                    &quiescence->state, &state,
                                    desired, memory_order_acq_rel,
                                    memory_order_acquire)) {
            return true;
        }
    }
}

bool wallpaper_ble_stop_quiescence_request(
    wallpaper_ble_stop_quiescence_t *quiescence,
    uint32_t generation)
{
    if (quiescence == NULL || generation == 0U) {
        return false;
    }
    uint64_t state = atomic_load_explicit(
        &quiescence->state, memory_order_acquire);
    for (;;) {
        const uint32_t flags = state_flags(state);
        if (state_generation(state) != generation ||
            (flags & STOP_CLOSED) != 0U) {
            return false;
        }
        if ((flags & STOP_SEALED) != 0U) {
            return true;
        }
        const uint64_t desired = state | STOP_REQUESTED;
        if (desired == state || atomic_compare_exchange_weak_explicit(
                                    &quiescence->state, &state,
                                    desired, memory_order_acq_rel,
                                    memory_order_acquire)) {
            return true;
        }
    }
}

bool wallpaper_ble_stop_quiescence_advertising_stopped(
    wallpaper_ble_stop_quiescence_t *quiescence,
    uint32_t generation)
{
    return add_stop_flag(
        quiescence, generation, STOP_ADVERTISING_STOPPED,
        STOP_REQUESTED);
}

bool wallpaper_ble_stop_quiescence_advertising_is_stopped(
    const wallpaper_ble_stop_quiescence_t *quiescence,
    uint32_t generation)
{
    if (quiescence == NULL || generation == 0U) {
        return false;
    }
    const uint64_t state = atomic_load_explicit(
        &quiescence->state, memory_order_acquire);
    const uint32_t flags = state_flags(state);
    return state_generation(state) == generation &&
           (flags & (STOP_ADVERTISING_STOPPED |
                     STOP_SEALED | STOP_CLOSED)) != 0U;
}

bool wallpaper_ble_stop_quiescence_ensure_advertising_stopped(
    wallpaper_ble_stop_quiescence_t *quiescence,
    uint32_t generation,
    wallpaper_ble_stop_advertising_attempt_fn attempt,
    void *ctx)
{
    if (wallpaper_ble_stop_quiescence_advertising_is_stopped(
            quiescence, generation)) {
        return true;
    }
    return attempt != NULL && attempt(ctx) &&
           wallpaper_ble_stop_quiescence_advertising_stopped(
               quiescence, generation);
}

static wallpaper_ble_stop_connect_entry_t
stop_quiescence_connect_enter(
    wallpaper_ble_stop_quiescence_t *quiescence,
    uint32_t generation, bool reopen_seal)
{
    if (quiescence == NULL || generation == 0U) {
        return WALLPAPER_BLE_STOP_CONNECT_STALE;
    }
    uint64_t state = atomic_load_explicit(
        &quiescence->state, memory_order_acquire);
    for (;;) {
        const uint32_t flags = state_flags(state);
        if (state_generation(state) != generation ||
            (flags & STOP_CONNECT_COUNT_MASK) ==
                STOP_CONNECT_COUNT_MASK) {
            return WALLPAPER_BLE_STOP_CONNECT_STALE;
        }
        if ((flags & STOP_CLOSED) != 0U) {
            return WALLPAPER_BLE_STOP_CONNECT_SEALED;
        }
        if ((flags & STOP_SEALED) != 0U && !reopen_seal) {
            return WALLPAPER_BLE_STOP_CONNECT_SEALED;
        }
        const uint64_t unsealed_state = reopen_seal
            ? state & ~((uint64_t)STOP_SEALED)
            : state;
        if (atomic_compare_exchange_weak_explicit(
                &quiescence->state, &state, unsealed_state + 1U,
                memory_order_acq_rel, memory_order_acquire)) {
            return (flags & STOP_REQUESTED) != 0U
                       ? WALLPAPER_BLE_STOP_CONNECT_STOPPING
                       : WALLPAPER_BLE_STOP_CONNECT_RUNNING;
        }
    }
}

wallpaper_ble_stop_connect_entry_t
wallpaper_ble_stop_quiescence_connect_enter(
    wallpaper_ble_stop_quiescence_t *quiescence,
    uint32_t generation)
{
    return stop_quiescence_connect_enter(
        quiescence, generation, false);
}

wallpaper_ble_stop_connect_entry_t
wallpaper_ble_stop_quiescence_connect_enter_reopen_seal(
    wallpaper_ble_stop_quiescence_t *quiescence,
    uint32_t generation)
{
    return stop_quiescence_connect_enter(
        quiescence, generation, true);
}

bool wallpaper_ble_stop_quiescence_connect_exit(
    wallpaper_ble_stop_quiescence_t *quiescence,
    uint32_t generation)
{
    if (quiescence == NULL || generation == 0U) {
        return false;
    }
    uint64_t state = atomic_load_explicit(
        &quiescence->state, memory_order_acquire);
    for (;;) {
        const uint32_t flags = state_flags(state);
        if (state_generation(state) != generation ||
            (flags & STOP_CONNECT_COUNT_MASK) == 0U) {
            return false;
        }
        if (atomic_compare_exchange_weak_explicit(
                &quiescence->state, &state, state - 1U,
                memory_order_acq_rel, memory_order_acquire)) {
            return true;
        }
    }
}

bool wallpaper_ble_stop_quiescence_is_quiescent(
    const wallpaper_ble_stop_quiescence_t *quiescence,
    uint32_t generation)
{
    if (quiescence == NULL || generation == 0U) {
        return false;
    }
    const uint64_t state = atomic_load_explicit(
        &quiescence->state, memory_order_acquire);
    const uint32_t flags = state_flags(state);
    return state_generation(state) == generation &&
           (flags & (STOP_SEALED | STOP_CLOSED)) != 0U &&
           (flags & STOP_CONNECT_COUNT_MASK) == 0U;
}

bool wallpaper_ble_stop_quiescence_try_seal(
    wallpaper_ble_stop_quiescence_t *quiescence,
    uint32_t generation, bool external_quiescent)
{
    if (quiescence == NULL || generation == 0U ||
        !external_quiescent) {
        return false;
    }
    uint64_t state = atomic_load_explicit(
        &quiescence->state, memory_order_acquire);
    for (;;) {
        const uint32_t flags = state_flags(state);
        if (state_generation(state) != generation ||
            (flags & STOP_CLOSED) != 0U) {
            return false;
        }
        if ((flags & STOP_SEALED) != 0U) {
            return true;
        }
        if ((flags & (STOP_REQUESTED |
                      STOP_ADVERTISING_STOPPED)) !=
                (STOP_REQUESTED | STOP_ADVERTISING_STOPPED) ||
            (flags & STOP_CONNECT_COUNT_MASK) != 0U) {
            return false;
        }
        if (atomic_compare_exchange_weak_explicit(
                &quiescence->state, &state,
                state | STOP_SEALED, memory_order_acq_rel,
                memory_order_acquire)) {
            return true;
        }
    }
}

bool wallpaper_ble_stop_quiescence_finish(
    wallpaper_ble_stop_quiescence_t *quiescence,
    uint32_t generation)
{
    if (quiescence == NULL || generation == 0U) {
        return false;
    }
    uint64_t state = atomic_load_explicit(
        &quiescence->state, memory_order_acquire);
    for (;;) {
        const uint32_t flags = state_flags(state);
        if (state_generation(state) != generation ||
            (flags & STOP_CONNECT_COUNT_MASK) != 0U) {
            return false;
        }
        if ((flags & STOP_CLOSED) != 0U) {
            return true;
        }
        if ((flags & STOP_SEALED) == 0U) {
            return false;
        }
        if (atomic_compare_exchange_weak_explicit(
                &quiescence->state, &state,
                (state & ~((uint64_t)STOP_SEALED)) | STOP_CLOSED,
                memory_order_acq_rel, memory_order_acquire)) {
            return true;
        }
    }
}
