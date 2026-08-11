#pragma once

#include <stdbool.h>
#include <stdatomic.h>
#include <stdint.h>

typedef struct {
    uint64_t session_epoch;
    uint64_t connection_incarnation;
    uint32_t transport_generation;
    uint16_t connection_handle;
} wallpaper_ble_stamp_t;

typedef struct {
    _Atomic uint64_t active_session_epoch;
    _Atomic uint64_t connection_incarnation;
    _Atomic uint64_t connection_incarnation_counter;
    _Atomic uint64_t authorized_incarnation;
    _Atomic uint64_t overflow_state;
    _Atomic uint32_t transport_generation;
    _Atomic uint16_t connection_handle;
} wallpaper_ble_fence_t;

void wallpaper_ble_fence_init(wallpaper_ble_fence_t *fence);
uint32_t wallpaper_ble_fence_begin_session(
    wallpaper_ble_fence_t *fence, uint64_t session_epoch);
void wallpaper_ble_fence_end_session(wallpaper_ble_fence_t *fence);
bool wallpaper_ble_fence_connect(
    wallpaper_ble_fence_t *fence, uint32_t callback_generation,
    uint16_t connection_handle, wallpaper_ble_stamp_t *stamp);
bool wallpaper_ble_fence_stamp_current(
    const wallpaper_ble_fence_t *fence, uint32_t callback_generation,
    uint16_t connection_handle, wallpaper_ble_stamp_t *stamp);
bool wallpaper_ble_fence_is_current(
    const wallpaper_ble_fence_t *fence, wallpaper_ble_stamp_t stamp);
bool wallpaper_ble_fence_authorize(
    wallpaper_ble_fence_t *fence, wallpaper_ble_stamp_t stamp);
bool wallpaper_ble_fence_deauthorize(
    wallpaper_ble_fence_t *fence, wallpaper_ble_stamp_t stamp);
bool wallpaper_ble_fence_is_authorized(
    const wallpaper_ble_fence_t *fence, wallpaper_ble_stamp_t stamp);
bool wallpaper_ble_fence_disconnect(
    wallpaper_ble_fence_t *fence, wallpaper_ble_stamp_t stamp);
bool wallpaper_ble_fence_record_overflow(
    wallpaper_ble_fence_t *fence, uint32_t callback_generation);
bool wallpaper_ble_fence_take_overflow(
    wallpaper_ble_fence_t *fence, uint32_t expected_generation);
