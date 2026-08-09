#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>

typedef struct {
    _Atomic uint64_t state;
} wallpaper_ble_disconnect_recovery_t;

typedef bool (*wallpaper_ble_disconnect_recovery_attempt_fn)(
    void *ctx, uint32_t generation);

void wallpaper_ble_disconnect_recovery_init(
    wallpaper_ble_disconnect_recovery_t *recovery);
bool wallpaper_ble_disconnect_recovery_hold(
    wallpaper_ble_disconnect_recovery_t *recovery,
    uint32_t generation);
bool wallpaper_ble_disconnect_recovery_is_held(
    const wallpaper_ble_disconnect_recovery_t *recovery);
uint32_t wallpaper_ble_disconnect_recovery_generation(
    const wallpaper_ble_disconnect_recovery_t *recovery);
bool wallpaper_ble_disconnect_recovery_acknowledge(
    wallpaper_ble_disconnect_recovery_t *recovery,
    uint32_t generation);
bool wallpaper_ble_disconnect_recovery_notification_finished(
    wallpaper_ble_disconnect_recovery_t *recovery,
    uint32_t generation);
bool wallpaper_ble_disconnect_recovery_try_claim(
    wallpaper_ble_disconnect_recovery_t *recovery,
    uint32_t generation);
bool wallpaper_ble_disconnect_recovery_retry(
    wallpaper_ble_disconnect_recovery_t *recovery,
    uint32_t generation);
bool wallpaper_ble_disconnect_recovery_release(
    wallpaper_ble_disconnect_recovery_t *recovery,
    uint32_t generation);
bool wallpaper_ble_disconnect_recovery_complete(
    wallpaper_ble_disconnect_recovery_t *recovery,
    uint32_t generation,
    wallpaper_ble_disconnect_recovery_attempt_fn attempt,
    void *ctx);
