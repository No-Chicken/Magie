#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>

typedef struct {
    _Atomic uint64_t state;
} wallpaper_ble_disconnect_recovery_t;

typedef enum {
    WALLPAPER_BLE_DISCONNECT_DELIVERY_EMPTY = 0,
    WALLPAPER_BLE_DISCONNECT_DELIVERY_ENQUEUE_IN_PROGRESS,
    WALLPAPER_BLE_DISCONNECT_DELIVERY_QUEUED,
    WALLPAPER_BLE_DISCONNECT_DELIVERY_PENDING,
    WALLPAPER_BLE_DISCONNECT_DELIVERY_DELIVERED,
} wallpaper_ble_disconnect_delivery_state_t;

typedef struct {
    _Atomic uint64_t state;
} wallpaper_ble_disconnect_delivery_t;

typedef enum {
    WALLPAPER_BLE_STOP_CONNECT_STALE = 0,
    WALLPAPER_BLE_STOP_CONNECT_RUNNING,
    WALLPAPER_BLE_STOP_CONNECT_STOPPING,
    WALLPAPER_BLE_STOP_CONNECT_SEALED,
} wallpaper_ble_stop_connect_entry_t;

typedef enum {
    WALLPAPER_BLE_START_PREFLIGHT_REJECTED = 0,
    WALLPAPER_BLE_START_PREFLIGHT_RETAINED,
    WALLPAPER_BLE_START_PREFLIGHT_READY,
} wallpaper_ble_start_preflight_t;

typedef struct {
    _Atomic uint64_t state;
} wallpaper_ble_stop_quiescence_t;

typedef bool (*wallpaper_ble_disconnect_recovery_attempt_fn)(
    void *ctx, uint32_t generation);
typedef bool (*wallpaper_ble_stop_advertising_attempt_fn)(void *ctx);

wallpaper_ble_start_preflight_t
wallpaper_ble_transport_start_preflight(
    bool initialized, uint64_t active_session_epoch,
    bool recovery_held, uint64_t requested_session_epoch,
    bool pairing_enabled, uint32_t passkey);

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

void wallpaper_ble_disconnect_delivery_init(
    wallpaper_ble_disconnect_delivery_t *delivery);
bool wallpaper_ble_disconnect_delivery_begin(
    wallpaper_ble_disconnect_delivery_t *delivery,
    uint32_t generation);
bool wallpaper_ble_disconnect_delivery_producer_complete(
    wallpaper_ble_disconnect_delivery_t *delivery,
    uint32_t generation, bool queued);
bool wallpaper_ble_disconnect_delivery_consume_queued(
    wallpaper_ble_disconnect_delivery_t *delivery,
    uint32_t generation);
bool wallpaper_ble_disconnect_delivery_take_pending(
    wallpaper_ble_disconnect_delivery_t *delivery,
    uint32_t generation);
bool wallpaper_ble_disconnect_delivery_clear(
    wallpaper_ble_disconnect_delivery_t *delivery,
    uint32_t generation);
wallpaper_ble_disconnect_delivery_state_t
wallpaper_ble_disconnect_delivery_state(
    const wallpaper_ble_disconnect_delivery_t *delivery,
    uint32_t generation);

void wallpaper_ble_stop_quiescence_init(
    wallpaper_ble_stop_quiescence_t *quiescence);
bool wallpaper_ble_stop_quiescence_begin(
    wallpaper_ble_stop_quiescence_t *quiescence,
    uint32_t generation);
bool wallpaper_ble_stop_quiescence_request(
    wallpaper_ble_stop_quiescence_t *quiescence,
    uint32_t generation);
bool wallpaper_ble_stop_quiescence_advertising_stopped(
    wallpaper_ble_stop_quiescence_t *quiescence,
    uint32_t generation);
bool wallpaper_ble_stop_quiescence_advertising_is_stopped(
    const wallpaper_ble_stop_quiescence_t *quiescence,
    uint32_t generation);
bool wallpaper_ble_stop_quiescence_ensure_advertising_stopped(
    wallpaper_ble_stop_quiescence_t *quiescence,
    uint32_t generation,
    wallpaper_ble_stop_advertising_attempt_fn attempt,
    void *ctx);
wallpaper_ble_stop_connect_entry_t
wallpaper_ble_stop_quiescence_connect_enter(
    wallpaper_ble_stop_quiescence_t *quiescence,
    uint32_t generation);
wallpaper_ble_stop_connect_entry_t
wallpaper_ble_stop_quiescence_connect_enter_reopen_seal(
    wallpaper_ble_stop_quiescence_t *quiescence,
    uint32_t generation);
bool wallpaper_ble_stop_quiescence_connect_exit(
    wallpaper_ble_stop_quiescence_t *quiescence,
    uint32_t generation);
bool wallpaper_ble_stop_quiescence_is_quiescent(
    const wallpaper_ble_stop_quiescence_t *quiescence,
    uint32_t generation);
bool wallpaper_ble_stop_quiescence_try_seal(
    wallpaper_ble_stop_quiescence_t *quiescence,
    uint32_t generation, bool external_quiescent);
bool wallpaper_ble_stop_quiescence_finish(
    wallpaper_ble_stop_quiescence_t *quiescence,
    uint32_t generation);
