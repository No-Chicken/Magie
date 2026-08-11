#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>

typedef enum {
    WALLPAPER_BLE_ADVERTISING_FAILED = 0,
    /* Request is accepted but not yet physically advertising. */
    WALLPAPER_BLE_ADVERTISING_DEFERRED = 1,
    /* The exact generation is physically advertising. */
    WALLPAPER_BLE_ADVERTISING_ACTIVE = 2,
    /* The requested epoch exists only to drive fail-closed cleanup. */
    WALLPAPER_BLE_ADVERTISING_CLEANUP_REQUIRED = 3,
} wallpaper_ble_advertising_result_t;

typedef enum {
    WALLPAPER_BLE_RECOVERY_HOLD_FAILED = 0,
    WALLPAPER_BLE_RECOVERY_HOLD_EXACT = 1,
    /* A newer arbiter generation was fenced and must remain held. */
    WALLPAPER_BLE_RECOVERY_HOLD_FAIL_CLOSED = 2,
} wallpaper_ble_recovery_hold_result_t;

typedef bool (*wallpaper_ble_advertising_start_fn)(
    void *ctx, uint32_t generation);
typedef void (*wallpaper_ble_advertising_abort_fn)(
    void *ctx, uint32_t generation);
typedef void (*wallpaper_ble_advertising_precommit_fn)(
    void *ctx, uint32_t generation);

typedef struct {
    _Atomic uint64_t state;
    _Atomic uint32_t host_epoch;
} wallpaper_ble_transport_readiness_t;

void wallpaper_ble_transport_readiness_init(
    wallpaper_ble_transport_readiness_t *readiness);
wallpaper_ble_advertising_result_t
wallpaper_ble_transport_readiness_request(
    wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation);
bool wallpaper_ble_transport_readiness_cancel(
    wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation);
bool wallpaper_ble_transport_readiness_inactive(
    wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation);
wallpaper_ble_recovery_hold_result_t
wallpaper_ble_transport_readiness_recovery_hold(
    wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation,
    bool *advertising_was_active);
bool wallpaper_ble_transport_readiness_recovery_release(
    wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation);
bool wallpaper_ble_transport_readiness_recovery_is_held(
    const wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation);
bool wallpaper_ble_transport_readiness_start_is_claimed(
    const wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation);
void wallpaper_ble_transport_readiness_host_reset(
    wallpaper_ble_transport_readiness_t *readiness);
wallpaper_ble_advertising_result_t
wallpaper_ble_transport_readiness_status(
    const wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation);
wallpaper_ble_advertising_result_t
wallpaper_ble_transport_readiness_dispatch(
    wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation,
    wallpaper_ble_advertising_start_fn start,
    wallpaper_ble_advertising_abort_fn abort,
    wallpaper_ble_advertising_precommit_fn before_active_commit,
    void *ctx);
wallpaper_ble_advertising_result_t
wallpaper_ble_transport_readiness_open(
    wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation,
    wallpaper_ble_advertising_start_fn start,
    wallpaper_ble_advertising_abort_fn abort,
    wallpaper_ble_advertising_precommit_fn before_active_commit,
    void *ctx);
wallpaper_ble_advertising_result_t
wallpaper_ble_transport_readiness_host_sync(
    wallpaper_ble_transport_readiness_t *readiness,
    uint32_t generation,
    wallpaper_ble_advertising_start_fn start,
    wallpaper_ble_advertising_abort_fn abort,
    wallpaper_ble_advertising_precommit_fn before_active_commit,
    void *ctx);
