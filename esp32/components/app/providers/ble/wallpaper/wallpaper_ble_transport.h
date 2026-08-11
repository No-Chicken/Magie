#pragma once

#include <stdbool.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "wallpaper_ble_fence.h"
#include "wallpaper_ble_notify_guard.h"
#include "wallpaper_protocol.h"
#include "wallpaper_owner_store.h"

/*
 * NimBLE host callbacks copy at most one negotiated ATT value into this
 * fixed queue and always use a zero-tick send. Queue overflow becomes one
 * coalesced WALLPAPER_BLE_EVENT_BUSY for the I/O worker; it never blocks the
 * host callback.
 */
#define WALLPAPER_BLE_CALLBACK_MAX_FRAME_BYTES 512U
#define WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH 8U
#define WALLPAPER_BLE_CALLBACK_CONTEXT_COUNT 4U
#define WALLPAPER_BLE_DEVICE_INFO_MAX_BYTES 32U

typedef enum {
    WALLPAPER_BLE_EVENT_CONNECTED = 0,
    WALLPAPER_BLE_EVENT_SECURED,
    WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED,
    WALLPAPER_BLE_EVENT_DISCONNECTED,
    WALLPAPER_BLE_EVENT_CONTROL_FRAME,
    WALLPAPER_BLE_EVENT_DATA_FRAME,
    WALLPAPER_BLE_EVENT_PASSKEY_DISPLAYED,
    WALLPAPER_BLE_EVENT_BUSY
} wallpaper_ble_event_type_t;

typedef struct {
    wallpaper_ble_event_type_t type;
    uint16_t connection_handle;
    uint64_t session_epoch;
    uint64_t connection_incarnation;
    uint32_t transport_generation;
    wallpaper_owner_identity_t peer;
    wallpaper_owner_security_t security;
    wallpaper_frame_header_t wire_header;
    bool wire_header_recognized;
    uint16_t frame_length;
    uint8_t frame[WALLPAPER_BLE_CALLBACK_MAX_FRAME_BYTES];
} wallpaper_ble_event_t;

typedef struct wallpaper_ble_callback_context_t {
    void *transport;
    uint64_t session_epoch;
    uint64_t connection_incarnation;
    uint32_t transport_generation;
    uint16_t connection_handle;
    bool in_use;
} wallpaper_ble_callback_context_t;

typedef struct {
    QueueHandle_t event_queue;
    portMUX_TYPE status_lock;
    portMUX_TYPE storage_info_lock;
    portMUX_TYPE authorization_lock;
    portMUX_TYPE callback_context_lock;
    wallpaper_ble_fence_t fence;
    wallpaper_ble_notify_guard_t notify_guard;
    _Atomic uint16_t connection_handle;
    _Atomic uint16_t authorized_connection_handle;
    _Atomic uint64_t active_session_epoch;
    _Atomic uint64_t connection_session_epoch;
    _Atomic uint32_t transport_generation;
    _Atomic uint32_t connection_generation;
    _Atomic uint32_t passkey;
    _Atomic bool passkey_valid;
    _Atomic bool host_ready;
    _Atomic bool advertising_requested;
    wallpaper_ble_stamp_t authorized_stamp;
    wallpaper_owner_identity_t authorized_peer;
    wallpaper_ble_stamp_t pending_authentication_failure_stamp;
    wallpaper_owner_identity_t pending_authentication_failure_peer;
    bool authorized_peer_valid;
    bool authentication_failure_pending;
    bool status_notify_subscribed;
    bool storage_info_notify_subscribed;
    wallpaper_ble_callback_context_t
        callback_contexts[WALLPAPER_BLE_CALLBACK_CONTEXT_COUNT];
    uint8_t own_address_type;
    uint16_t control_value_handle;
    uint16_t data_value_handle;
    uint16_t status_value_handle;
    uint16_t device_info_value_handle;
    uint16_t capabilities_value_handle;
    uint16_t storage_info_value_handle;
    uint8_t status_value[WALLPAPER_STATUS_FRAME_BYTES];
    uint8_t capabilities_value[WALLPAPER_CAPABILITIES_BYTES];
    uint8_t storage_info_value[WALLPAPER_STORAGE_INFO_BYTES];
    uint16_t status_length;
    bool storage_info_valid;
    bool initialized;
} wallpaper_ble_transport_t;

esp_err_t wallpaper_ble_transport_init(
    wallpaper_ble_transport_t *transport);
esp_err_t wallpaper_ble_transport_deinit(
    wallpaper_ble_transport_t *transport);
bool wallpaper_ble_transport_start_advertising(
    wallpaper_ble_transport_t *transport,
    bool pairing_enabled, uint32_t passkey,
    uint64_t session_epoch);
void wallpaper_ble_transport_stop_advertising(
    wallpaper_ble_transport_t *transport);
void wallpaper_ble_transport_disconnect(
    wallpaper_ble_transport_t *transport);
bool wallpaper_ble_transport_take_event(
    wallpaper_ble_transport_t *transport,
    uint64_t expected_session_epoch,
    wallpaper_ble_event_t *event);
uint32_t wallpaper_ble_transport_generation(
    const wallpaper_ble_transport_t *transport);
void wallpaper_ble_transport_authorize_connection(
    wallpaper_ble_transport_t *transport,
    uint16_t connection_handle, uint64_t connection_incarnation,
    wallpaper_owner_identity_t peer, bool authorized);
bool wallpaper_ble_transport_event_is_current(
    const wallpaper_ble_transport_t *transport,
    const wallpaper_ble_event_t *event);
bool wallpaper_ble_transport_revoke_authorized_event(
    wallpaper_ble_transport_t *transport,
    const wallpaper_ble_event_t *event);
bool wallpaper_ble_transport_publish_status(
    wallpaper_ble_transport_t *transport,
    const uint8_t *bytes, size_t length);
bool wallpaper_ble_transport_publish_storage_info(
    wallpaper_ble_transport_t *transport,
    const uint8_t *bytes, size_t length);
bool wallpaper_ble_transport_factory_reset(
    wallpaper_ble_transport_t *transport);
