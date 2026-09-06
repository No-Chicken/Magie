#pragma once

#include <stdbool.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "wallpaper_ble_disconnect_recovery.h"
#include "wallpaper_ble_fence.h"
#include "wallpaper_ble_notify_guard.h"
#include "wallpaper_ble_transport_readiness.h"
#include "wallpaper_protocol.h"
#include "wallpaper_owner_store.h"
#include "wallpaper_rebind_journal.h"
#include "wallpaper_rebind_session.h"

/*
 * NimBLE host callbacks copy at most one negotiated ATT value into this
 * fixed queue and always use a zero-tick send. A queue-full DISCONNECTED is
 * retained in one fixed exact-recovery slot and delivered after the FIFO;
 * other overflow becomes one coalesced WALLPAPER_BLE_EVENT_BUSY. The host
 * callback never blocks.
 */
#define WALLPAPER_BLE_CALLBACK_MAX_FRAME_BYTES 512U
#define WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH 8U
#define WALLPAPER_BLE_CALLBACK_CONTEXT_COUNT 4U
#define WALLPAPER_BLE_DEVICE_INFO_MAX_BYTES 32U

typedef enum {
    WALLPAPER_BLE_EVENT_CONNECTED = 0,
    WALLPAPER_BLE_EVENT_IDENTITY_RESOLVED,
    WALLPAPER_BLE_EVENT_SECURED,
    WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED,
    WALLPAPER_BLE_EVENT_DISCONNECTED,
    WALLPAPER_BLE_EVENT_CONTROL_FRAME,
    WALLPAPER_BLE_EVENT_DATA_FRAME,
    WALLPAPER_BLE_EVENT_PASSKEY_DISPLAYED,
    WALLPAPER_BLE_EVENT_REBIND_FRAME,
    WALLPAPER_BLE_EVENT_BUSY
} wallpaper_ble_event_type_t;

typedef struct {
    wallpaper_ble_event_type_t type;
    uint16_t connection_handle;
    uint64_t session_epoch;
    uint64_t connection_incarnation;
    uint64_t event_time_ms;
    uint32_t transport_generation;
    uint32_t authorization_generation;
    wallpaper_owner_identity_t peer;
    wallpaper_owner_security_t security;
    wallpaper_frame_header_t wire_header;
    bool wire_header_recognized;
    uint16_t frame_length;
    uint8_t frame[WALLPAPER_BLE_CALLBACK_MAX_FRAME_BYTES];
} wallpaper_ble_event_t;

typedef struct wallpaper_ble_callback_context_t {
    void *transport;
    uint32_t callback_token;
    uint64_t session_epoch;
    uint64_t connection_incarnation;
    uint32_t transport_generation;
    uint16_t connection_handle;
    bool stop_connect_entered;
    bool in_use;
} wallpaper_ble_callback_context_t;

typedef struct {
    uint16_t connection_handle;
    uint32_t callback_token;
    uint32_t transport_generation;
    bool resume_advertising;
    bool rejection_confirmed;
    bool retry_claimed;
    bool disconnect_observed;
    bool valid;
} wallpaper_ble_rejected_connection_t;

typedef struct {
    wallpaper_rebind_candidate_t candidate;
    uint8_t nonce[WALLPAPER_REBIND_NONCE_BYTES];
    uint32_t passkey;
    uint64_t deadline_ms;
    bool repeat_pairing_ready;
    bool armed;
} wallpaper_ble_candidate_passkey_t;

typedef enum {
    WALLPAPER_BLE_DISCONNECT_STOP_BLOCKED = 0,
    WALLPAPER_BLE_DISCONNECT_STOP_RECONNECT,
    WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT,
} wallpaper_ble_disconnect_stop_status_t;

typedef struct {
    QueueHandle_t event_queue;
    portMUX_TYPE status_lock;
    portMUX_TYPE storage_info_lock;
    portMUX_TYPE authorization_lock;
    portMUX_TYPE callback_context_lock;
    portMUX_TYPE candidate_lock;
    portMUX_TYPE disconnect_recovery_lock;
    StaticSemaphore_t bond_store_mutex_storage;
    SemaphoreHandle_t bond_store_mutex;
    wallpaper_ble_fence_t fence;
    wallpaper_ble_notify_guard_t notify_guard;
    wallpaper_ble_disconnect_recovery_t disconnect_recovery;
    wallpaper_ble_stop_quiescence_t stop_quiescence;
    wallpaper_ble_transport_readiness_t advertising_readiness;
    _Atomic uint16_t connection_handle;
    _Atomic uint16_t authorized_connection_handle;
    _Atomic uint64_t active_session_epoch;
    _Atomic uint64_t connection_session_epoch;
    _Atomic uint32_t transport_generation;
    _Atomic uint32_t connection_generation;
    _Atomic uint32_t authorization_generation;
    _Atomic bool advertising_stop_retry_required;
    wallpaper_ble_stamp_t authorized_stamp;
    wallpaper_owner_identity_t authorized_peer;
    wallpaper_ble_stamp_t pending_authentication_failure_stamp;
    wallpaper_owner_identity_t pending_authentication_failure_peer;
    wallpaper_ble_candidate_passkey_t candidate_passkey;
    wallpaper_rebind_candidate_t disconnect_recovery_candidate;
    wallpaper_rebind_candidate_t last_acknowledged_disconnect;
    wallpaper_rebind_candidate_t disconnect_stop_candidate;
    wallpaper_rebind_candidate_t live_connection_candidate;
    wallpaper_rebind_candidate_t queued_connected_candidate;
    wallpaper_rebind_candidate_t pending_rebind_request_candidate;
    wallpaper_ble_event_t pending_disconnect_event;
    wallpaper_ble_event_t deferred_event;
    wallpaper_ble_disconnect_delivery_t disconnect_delivery;
    bool authorized_peer_valid;
    bool authentication_failure_pending;
    bool authentication_failure_active;
    bool authentication_failure_requires_revoke;
    bool status_notify_subscribed;
    bool storage_info_notify_subscribed;
    bool rebind_notify_subscribed;
    bool last_acknowledged_disconnect_valid;
    bool disconnect_stop_intent_valid;
    bool live_connection_candidate_valid;
    bool queued_connected_candidate_valid;
    bool pending_rebind_request_valid;
    bool deferred_event_valid;
    bool connect_registry_closed;
    uint32_t connect_registry_generation;
    uint8_t pending_rebind_request_count;
    bool disconnect_completion_watermark_valid;
    uint32_t disconnect_completion_watermark_generation;
    uint64_t disconnect_completion_watermark_incarnation;
    uint32_t next_callback_token;
    wallpaper_ble_callback_context_t
        callback_contexts[WALLPAPER_BLE_CALLBACK_CONTEXT_COUNT];
    wallpaper_ble_rejected_connection_t
        rejected_connections[WALLPAPER_BLE_CALLBACK_CONTEXT_COUNT];
    uint8_t own_address_type;
    uint16_t control_value_handle;
    uint16_t data_value_handle;
    uint16_t status_value_handle;
    uint16_t device_info_value_handle;
    uint16_t capabilities_value_handle;
    uint16_t storage_info_value_handle;
    uint16_t rebind_value_handle;
    uint8_t status_value[WALLPAPER_STATUS_FRAME_BYTES];
    uint8_t capabilities_value[WALLPAPER_CAPABILITIES_BYTES];
    uint8_t storage_info_value[WALLPAPER_STORAGE_INFO_BYTES];
    uint16_t status_length;
    bool storage_info_valid;
    bool host_stopped;
    bool initialized;
} wallpaper_ble_transport_t;

esp_err_t wallpaper_ble_transport_init(
    wallpaper_ble_transport_t *transport);
esp_err_t wallpaper_ble_transport_deinit(
    wallpaper_ble_transport_t *transport);
bool wallpaper_ble_transport_poll(
    wallpaper_ble_transport_t *transport);
wallpaper_ble_advertising_result_t
wallpaper_ble_transport_start_advertising(
    wallpaper_ble_transport_t *transport,
    bool pairing_enabled, uint32_t passkey,
    uint64_t session_epoch);
/*
 * DEFERRED means OPEN was accepted without claiming physical advertising.
 * Task 6 may poll this after host sync/recovery; asynchronous persistent
 * start failure becomes FAILED and must be closed through the normal worker
 * stop path. ACTIVE alone means NimBLE accepted the advertising procedure.
 */
wallpaper_ble_advertising_result_t
wallpaper_ble_transport_advertising_status(
    const wallpaper_ble_transport_t *transport);
bool wallpaper_ble_transport_stop_advertising(
    wallpaper_ble_transport_t *transport);
bool wallpaper_ble_transport_begin_stop(
    wallpaper_ble_transport_t *transport,
    uint64_t expected_session_epoch);
void wallpaper_ble_transport_disconnect(
    wallpaper_ble_transport_t *transport);
bool wallpaper_ble_transport_disconnect_candidate(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *expected_candidate);
bool wallpaper_ble_transport_acknowledge_disconnect_recovery(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *expected_candidate);
bool wallpaper_ble_transport_acknowledge_disconnect_for_stop(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *expected_candidate);
bool wallpaper_ble_transport_disconnect_recovery_released(
    const wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *expected_candidate);
wallpaper_ble_disconnect_stop_status_t
wallpaper_ble_transport_disconnect_stop_status(
    const wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *expected_candidate,
    wallpaper_rebind_candidate_t *replacement_candidate);
bool wallpaper_ble_transport_take_event(
    wallpaper_ble_transport_t *transport,
    uint64_t expected_session_epoch,
    wallpaper_ble_event_t *event);
uint32_t wallpaper_ble_transport_generation(
    const wallpaper_ble_transport_t *transport);
bool wallpaper_ble_transport_authorize_connection(
    wallpaper_ble_transport_t *transport,
    uint16_t connection_handle, uint64_t connection_incarnation,
    wallpaper_owner_identity_t peer, bool authorized);
bool wallpaper_ble_transport_deauthorize_candidate(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *candidate);
bool wallpaper_ble_transport_event_is_current(
    const wallpaper_ble_transport_t *transport,
    const wallpaper_ble_event_t *event);
bool wallpaper_ble_transport_event_is_authorized(
    wallpaper_ble_transport_t *transport,
    const wallpaper_ble_event_t *event);
bool wallpaper_ble_transport_candidate_is_current(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *candidate);
bool wallpaper_ble_transport_candidate_is_live(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *candidate);
bool wallpaper_ble_transport_rebind_request_pending(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *candidate);
bool wallpaper_ble_transport_revoke_authorized_event(
    wallpaper_ble_transport_t *transport,
    const wallpaper_ble_event_t *event);
bool wallpaper_ble_transport_publish_status(
    wallpaper_ble_transport_t *transport,
    const uint8_t *bytes, size_t length);
bool wallpaper_ble_transport_publish_storage_info(
    wallpaper_ble_transport_t *transport,
    const uint8_t *bytes, size_t length);
bool wallpaper_ble_transport_set_candidate_passkey(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *candidate,
    const uint8_t nonce[WALLPAPER_REBIND_NONCE_BYTES],
    uint32_t passkey, uint64_t deadline_ms);
bool wallpaper_ble_transport_migrate_candidate_identity(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *current_candidate,
    const wallpaper_rebind_candidate_t *resolved_candidate);
bool wallpaper_ble_transport_mark_repeat_pairing_ready(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *candidate);
bool wallpaper_ble_transport_initiate_security(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *candidate);
void wallpaper_ble_transport_clear_candidate_passkey(
    wallpaper_ble_transport_t *transport);
bool wallpaper_ble_transport_publish_rebind_status(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *expected_candidate,
    const uint8_t bytes[WALLPAPER_REBIND_STATUS_BYTES]);
bool wallpaper_ble_transport_snapshot_bond(
    wallpaper_ble_transport_t *transport,
    wallpaper_owner_identity_t owner,
    wallpaper_rebind_journal_record_t *snapshot);
bool wallpaper_ble_transport_restore_bond(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_journal_record_t *snapshot);
bool wallpaper_ble_transport_delete_bond(
    wallpaper_ble_transport_t *transport,
    wallpaper_owner_identity_t identity);
bool wallpaper_ble_transport_bond_exists(
    wallpaper_ble_transport_t *transport,
    wallpaper_owner_identity_t identity);
bool wallpaper_ble_transport_reconcile_owner_bonds(
    wallpaper_ble_transport_t *transport, bool owner_present,
    wallpaper_owner_identity_t owner);
bool wallpaper_ble_transport_factory_reset(
    wallpaper_ble_transport_t *transport);
