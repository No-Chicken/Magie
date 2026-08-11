#include "wallpaper_ble_fence.h"

#include <string.h>

static uint32_t next_generation(wallpaper_ble_fence_t *fence)
{
    uint32_t value = atomic_load_explicit(
        &fence->transport_generation, memory_order_relaxed);
    ++value;
    return value == 0U ? 1U : value;
}

static uint64_t next_incarnation(wallpaper_ble_fence_t *fence)
{
    uint64_t value = atomic_load_explicit(
        &fence->connection_incarnation_counter, memory_order_relaxed);
    ++value;
    if (value == 0U) {
        value = 1U;
    }
    atomic_store_explicit(
        &fence->connection_incarnation_counter,
        value, memory_order_relaxed);
    return value;
}

void wallpaper_ble_fence_init(wallpaper_ble_fence_t *fence)
{
    memset(fence, 0, sizeof(*fence));
    atomic_init(&fence->active_session_epoch, 0U);
    atomic_init(&fence->connection_incarnation, 0U);
    atomic_init(&fence->connection_incarnation_counter, 0U);
    atomic_init(&fence->authorized_incarnation, 0U);
    atomic_init(&fence->overflow_state, 0U);
    atomic_init(&fence->transport_generation, 0U);
    atomic_init(&fence->connection_handle, 0U);
}

uint32_t wallpaper_ble_fence_begin_session(
    wallpaper_ble_fence_t *fence, uint64_t session_epoch)
{
    if (fence == NULL || session_epoch == 0U) {
        return 0U;
    }
    atomic_store_explicit(
        &fence->active_session_epoch, 0U, memory_order_release);
    const uint32_t generation = next_generation(fence);
    atomic_store_explicit(
        &fence->transport_generation, generation, memory_order_release);
    atomic_store_explicit(
        &fence->connection_incarnation, 0U, memory_order_release);
    atomic_store_explicit(
        &fence->authorized_incarnation, 0U, memory_order_release);
    atomic_store_explicit(
        &fence->overflow_state, 0U, memory_order_release);
    atomic_store_explicit(
        &fence->active_session_epoch, session_epoch, memory_order_release);
    return generation;
}

void wallpaper_ble_fence_end_session(wallpaper_ble_fence_t *fence)
{
    if (fence == NULL) {
        return;
    }
    atomic_store_explicit(
        &fence->active_session_epoch, 0U, memory_order_release);
    atomic_store_explicit(
        &fence->transport_generation,
        next_generation(fence), memory_order_release);
    atomic_store_explicit(
        &fence->connection_incarnation, 0U, memory_order_release);
    atomic_store_explicit(
        &fence->authorized_incarnation, 0U, memory_order_release);
    atomic_store_explicit(
        &fence->overflow_state, 0U, memory_order_release);
}

bool wallpaper_ble_fence_connect(
    wallpaper_ble_fence_t *fence, uint32_t callback_generation,
    uint16_t connection_handle, wallpaper_ble_stamp_t *stamp)
{
    if (fence == NULL || stamp == NULL ||
        callback_generation == 0U ||
        callback_generation != atomic_load_explicit(
                                   &fence->transport_generation,
                                   memory_order_acquire)) {
        return false;
    }
    const uint64_t epoch = atomic_load_explicit(
        &fence->active_session_epoch, memory_order_acquire);
    if (epoch == 0U) {
        return false;
    }
    const uint64_t incarnation = next_incarnation(fence);
    atomic_store_explicit(
        &fence->authorized_incarnation, 0U, memory_order_release);
    atomic_store_explicit(
        &fence->connection_handle, connection_handle, memory_order_release);
    atomic_store_explicit(
        &fence->connection_incarnation, incarnation, memory_order_release);
    *stamp = (wallpaper_ble_stamp_t){
        .session_epoch = epoch,
        .connection_incarnation = incarnation,
        .transport_generation = callback_generation,
        .connection_handle = connection_handle,
    };
    return wallpaper_ble_fence_is_current(fence, *stamp);
}

bool wallpaper_ble_fence_stamp_current(
    const wallpaper_ble_fence_t *fence, uint32_t callback_generation,
    uint16_t connection_handle, wallpaper_ble_stamp_t *stamp)
{
    if (fence == NULL || stamp == NULL) {
        return false;
    }
    *stamp = (wallpaper_ble_stamp_t){
        .session_epoch = atomic_load_explicit(
            &fence->active_session_epoch, memory_order_acquire),
        .connection_incarnation = atomic_load_explicit(
            &fence->connection_incarnation, memory_order_acquire),
        .transport_generation = callback_generation,
        .connection_handle = connection_handle,
    };
    return wallpaper_ble_fence_is_current(fence, *stamp);
}

bool wallpaper_ble_fence_is_current(
    const wallpaper_ble_fence_t *fence, wallpaper_ble_stamp_t stamp)
{
    return fence != NULL && stamp.session_epoch != 0U &&
           stamp.connection_incarnation != 0U &&
           stamp.transport_generation != 0U &&
           stamp.session_epoch == atomic_load_explicit(
                                      &fence->active_session_epoch,
                                      memory_order_acquire) &&
           stamp.transport_generation == atomic_load_explicit(
                                             &fence->transport_generation,
                                             memory_order_acquire) &&
           stamp.connection_incarnation == atomic_load_explicit(
                                               &fence->connection_incarnation,
                                               memory_order_acquire) &&
           stamp.connection_handle == atomic_load_explicit(
                                          &fence->connection_handle,
                                          memory_order_acquire);
}

bool wallpaper_ble_fence_authorize(
    wallpaper_ble_fence_t *fence, wallpaper_ble_stamp_t stamp)
{
    if (!wallpaper_ble_fence_is_current(fence, stamp)) {
        return false;
    }
    atomic_store_explicit(
        &fence->authorized_incarnation,
        stamp.connection_incarnation, memory_order_release);
    if (!wallpaper_ble_fence_is_current(fence, stamp)) {
        atomic_store_explicit(
            &fence->authorized_incarnation, 0U, memory_order_release);
        return false;
    }
    return true;
}

bool wallpaper_ble_fence_is_authorized(
    const wallpaper_ble_fence_t *fence, wallpaper_ble_stamp_t stamp)
{
    return wallpaper_ble_fence_is_current(fence, stamp) &&
           atomic_load_explicit(
               &fence->authorized_incarnation,
               memory_order_acquire) == stamp.connection_incarnation;
}

bool wallpaper_ble_fence_deauthorize(
    wallpaper_ble_fence_t *fence, wallpaper_ble_stamp_t stamp)
{
    if (fence == NULL) {
        return false;
    }
    uint64_t expected = stamp.connection_incarnation;
    if (!wallpaper_ble_fence_is_current(fence, stamp) ||
        !atomic_compare_exchange_strong_explicit(
            &fence->authorized_incarnation, &expected, 0U,
            memory_order_acq_rel, memory_order_acquire)) {
        return expected == 0U;
    }
    return true;
}

bool wallpaper_ble_fence_disconnect(
    wallpaper_ble_fence_t *fence, wallpaper_ble_stamp_t stamp)
{
    if (!wallpaper_ble_fence_is_current(fence, stamp)) {
        return false;
    }
    atomic_store_explicit(
        &fence->authorized_incarnation, 0U, memory_order_release);
    atomic_store_explicit(
        &fence->connection_incarnation, 0U, memory_order_release);
    return true;
}

static uint64_t packed_overflow(uint32_t generation)
{
    return ((uint64_t)generation << 1U) | UINT64_C(1);
}

bool wallpaper_ble_fence_record_overflow(
    wallpaper_ble_fence_t *fence, uint32_t callback_generation)
{
    if (fence == NULL || callback_generation == 0U) {
        return false;
    }
    uint64_t expected = atomic_load_explicit(
        &fence->overflow_state, memory_order_acquire);
    const uint64_t desired = packed_overflow(callback_generation);
    do {
        if (callback_generation != atomic_load_explicit(
                                       &fence->transport_generation,
                                       memory_order_acquire)) {
            return false;
        }
        if (expected == desired) {
            return true;
        }
    } while (!atomic_compare_exchange_weak_explicit(
        &fence->overflow_state, &expected, desired,
        memory_order_acq_rel, memory_order_acquire));
    if (callback_generation == atomic_load_explicit(
                                   &fence->transport_generation,
                                   memory_order_acquire)) {
        return true;
    }
    expected = desired;
    (void)atomic_compare_exchange_strong_explicit(
        &fence->overflow_state, &expected, 0U,
        memory_order_acq_rel, memory_order_acquire);
    return false;
}

bool wallpaper_ble_fence_take_overflow(
    wallpaper_ble_fence_t *fence, uint32_t expected_generation)
{
    if (fence == NULL || expected_generation == 0U) {
        return false;
    }
    uint64_t expected = packed_overflow(expected_generation);
    return atomic_compare_exchange_strong_explicit(
               &fence->overflow_state, &expected, 0U,
               memory_order_acq_rel, memory_order_acquire) &&
           expected_generation == atomic_load_explicit(
                                      &fence->transport_generation,
                                      memory_order_acquire);
}
