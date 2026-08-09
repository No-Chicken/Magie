#include "wallpaper_ble_disconnect_recovery.h"

#include <stddef.h>

enum {
    RECOVERY_HELD = 1U << 0,
    RECOVERY_ACKNOWLEDGED = 1U << 1,
    RECOVERY_NOTIFICATION_FINISHED = 1U << 2,
    RECOVERY_CLAIMED = 1U << 3,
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
