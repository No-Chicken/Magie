#include "wallpaper_ble_transport.h"

#include <inttypes.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "host/ble_att.h"
#include "host/ble_gap.h"
#include "host/ble_gatt.h"
#include "host/ble_hs.h"
#include "host/ble_hs_mbuf.h"
#include "host/ble_sm.h"
#include "host/ble_store.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "os/os_mbuf.h"
#include "services/gap/ble_svc_gap.h"

/* Canonical v1 UUIDs:
 * A7E50000-7D3B-4F62-8A71-42E0C6B2E001 service
 * A7E50001-7D3B-4F62-8A71-42E0C6B2E001 Control
 * A7E50002-7D3B-4F62-8A71-42E0C6B2E001 Data
 * A7E50003-7D3B-4F62-8A71-42E0C6B2E001 Status
 * A7E50004-7D3B-4F62-8A71-42E0C6B2E001 Device Info
 * A7E50005-7D3B-4F62-8A71-42E0C6B2E001 Capabilities
 * A7E50006-7D3B-4F62-8A71-42E0C6B2E001 Storage Info
 * A7E50007-7D3B-4F62-8A71-42E0C6B2E001 Rebind
 */
static const ble_uuid128_t k_service_uuid = BLE_UUID128_INIT(
    0x01, 0xe0, 0xb2, 0xc6, 0xe0, 0x42, 0x71, 0x8a,
    0x62, 0x4f, 0x3b, 0x7d, 0x00, 0x00, 0xe5, 0xa7);
static const ble_uuid128_t k_control_uuid = BLE_UUID128_INIT(
    0x01, 0xe0, 0xb2, 0xc6, 0xe0, 0x42, 0x71, 0x8a,
    0x62, 0x4f, 0x3b, 0x7d, 0x01, 0x00, 0xe5, 0xa7);
static const ble_uuid128_t k_data_uuid = BLE_UUID128_INIT(
    0x01, 0xe0, 0xb2, 0xc6, 0xe0, 0x42, 0x71, 0x8a,
    0x62, 0x4f, 0x3b, 0x7d, 0x02, 0x00, 0xe5, 0xa7);
static const ble_uuid128_t k_status_uuid = BLE_UUID128_INIT(
    0x01, 0xe0, 0xb2, 0xc6, 0xe0, 0x42, 0x71, 0x8a,
    0x62, 0x4f, 0x3b, 0x7d, 0x03, 0x00, 0xe5, 0xa7);
static const ble_uuid128_t k_device_info_uuid = BLE_UUID128_INIT(
    0x01, 0xe0, 0xb2, 0xc6, 0xe0, 0x42, 0x71, 0x8a,
    0x62, 0x4f, 0x3b, 0x7d, 0x04, 0x00, 0xe5, 0xa7);
static const ble_uuid128_t k_capabilities_uuid = BLE_UUID128_INIT(
    0x01, 0xe0, 0xb2, 0xc6, 0xe0, 0x42, 0x71, 0x8a,
    0x62, 0x4f, 0x3b, 0x7d, 0x05, 0x00, 0xe5, 0xa7);
static const ble_uuid128_t k_storage_info_uuid = BLE_UUID128_INIT(
    0x01, 0xe0, 0xb2, 0xc6, 0xe0, 0x42, 0x71, 0x8a,
    0x62, 0x4f, 0x3b, 0x7d, 0x06, 0x00, 0xe5, 0xa7);
static const ble_uuid128_t k_rebind_uuid = BLE_UUID128_INIT(
    0x01, 0xe0, 0xb2, 0xc6, 0xe0, 0x42, 0x71, 0x8a,
    0x62, 0x4f, 0x3b, 0x7d, 0x07, 0x00, 0xe5, 0xa7);

static const char k_device_info[] = "EEPaki Wallpaper Transfer v1";
static const char *const k_tag = "wallpaper_ble";
static wallpaper_ble_transport_t *s_transport;

void ble_store_config_init(void);

/*
 * ESP-IDF v5.5.4's public ble_store_read/write/delete entry points acquire
 * the NimBLE host lock around the configured store callbacks. Worker-facing
 * adapters must call those public APIs without nesting the private host lock.
 */
#define WALLPAPER_BLE_PHYSICAL_BOND_CAPACITY 2U

_Static_assert(
    CONFIG_BT_NIMBLE_MAX_BONDS == WALLPAPER_BLE_PHYSICAL_BOND_CAPACITY,
    "Wallpaper rebind requires two physical bond slots");
_Static_assert(
    CONFIG_BT_NIMBLE_MAX_CONNECTIONS == 1,
    "Wallpaper transport supports exactly one connection");

static wallpaper_ble_callback_context_t *acquire_callback_context(
    wallpaper_ble_transport_t *transport,
    uint64_t session_epoch, uint32_t transport_generation,
    uint64_t connection_incarnation, uint16_t connection_handle)
{
    wallpaper_ble_callback_context_t *result = NULL;
    portENTER_CRITICAL(&transport->callback_context_lock);
    for (size_t index = 0U;
         index < WALLPAPER_BLE_CALLBACK_CONTEXT_COUNT; ++index) {
        wallpaper_ble_callback_context_t *candidate =
            &transport->callback_contexts[index];
        if (!candidate->in_use) {
            candidate->transport = transport;
            candidate->session_epoch = session_epoch;
            candidate->connection_incarnation =
                connection_incarnation;
            candidate->transport_generation =
                transport_generation;
            candidate->connection_handle = connection_handle;
            candidate->in_use = true;
            result = candidate;
            break;
        }
    }
    portEXIT_CRITICAL(&transport->callback_context_lock);
    return result;
}

static void release_callback_context(
    wallpaper_ble_callback_context_t *context)
{
    if (context == NULL || context->transport == NULL) {
        return;
    }
    wallpaper_ble_transport_t *transport = context->transport;
    portENTER_CRITICAL(&transport->callback_context_lock);
    memset(context, 0, sizeof(*context));
    portEXIT_CRITICAL(&transport->callback_context_lock);
}

static bool snapshot_connection_callback_context(
    wallpaper_ble_transport_t *transport, uint16_t connection_handle,
    wallpaper_ble_stamp_t *stamp)
{
    bool found = false;
    portENTER_CRITICAL(&transport->callback_context_lock);
    for (size_t index = 0U;
         index < WALLPAPER_BLE_CALLBACK_CONTEXT_COUNT; ++index) {
        const wallpaper_ble_callback_context_t *context =
            &transport->callback_contexts[index];
        if (context->in_use &&
            context->connection_incarnation != 0U &&
            context->connection_handle == connection_handle) {
            *stamp = (wallpaper_ble_stamp_t){
                .session_epoch = context->session_epoch,
                .connection_incarnation =
                    context->connection_incarnation,
                .transport_generation =
                    context->transport_generation,
                .connection_handle = context->connection_handle,
            };
            found = true;
            break;
        }
    }
    portEXIT_CRITICAL(&transport->callback_context_lock);
    return found;
}

static void release_connection_callback_context(
    wallpaper_ble_transport_t *transport,
    wallpaper_ble_stamp_t stamp)
{
    bool stop_connect_entered = false;
    portENTER_CRITICAL(&transport->callback_context_lock);
    for (size_t index = 0U;
         index < WALLPAPER_BLE_CALLBACK_CONTEXT_COUNT; ++index) {
        wallpaper_ble_callback_context_t *context =
            &transport->callback_contexts[index];
        if (context->in_use &&
            context->session_epoch == stamp.session_epoch &&
            context->connection_incarnation ==
                stamp.connection_incarnation &&
            context->transport_generation ==
                stamp.transport_generation &&
            context->connection_handle ==
                stamp.connection_handle) {
            stop_connect_entered = context->stop_connect_entered;
            memset(context, 0, sizeof(*context));
            break;
        }
    }
    portEXIT_CRITICAL(&transport->callback_context_lock);
    if (stop_connect_entered) {
        (void)wallpaper_ble_stop_quiescence_connect_exit(
            &transport->stop_quiescence,
            stamp.transport_generation);
    }
}

static bool stamp_gap_event(
    const wallpaper_ble_transport_t *transport,
    uint32_t callback_generation,
    wallpaper_ble_event_t *event)
{
    const uint32_t generation = atomic_load_explicit(
        &transport->transport_generation, memory_order_acquire);
    const uint64_t epoch = atomic_load_explicit(
        &transport->active_session_epoch, memory_order_acquire);
    if (callback_generation == 0U ||
        callback_generation != generation || epoch == 0U ||
        generation != atomic_load_explicit(
                          &transport->transport_generation,
                          memory_order_acquire) ||
        epoch != atomic_load_explicit(
                     &transport->active_session_epoch,
                     memory_order_acquire)) {
        return false;
    }
    event->transport_generation = generation;
    event->session_epoch = epoch;
    return true;
}

static bool stamp_connection_event(
    const wallpaper_ble_transport_t *transport,
    uint16_t connection_handle,
    wallpaper_ble_event_t *event)
{
    const uint16_t current_handle = atomic_load_explicit(
        &transport->connection_handle, memory_order_acquire);
    const uint32_t connection_generation = atomic_load_explicit(
        &transport->connection_generation, memory_order_acquire);
    const uint64_t connection_epoch = atomic_load_explicit(
        &transport->connection_session_epoch, memory_order_acquire);
    if (connection_handle == BLE_HS_CONN_HANDLE_NONE ||
        connection_handle != current_handle ||
        connection_generation == 0U ||
        connection_generation != atomic_load_explicit(
                                     &transport->transport_generation,
                                     memory_order_acquire) ||
        connection_epoch == 0U ||
        connection_epoch != atomic_load_explicit(
                                &transport->active_session_epoch,
                                memory_order_acquire) ||
        current_handle != atomic_load_explicit(
                              &transport->connection_handle,
                              memory_order_acquire) ||
        connection_generation != atomic_load_explicit(
                                     &transport->connection_generation,
                                     memory_order_acquire) ||
        connection_epoch != atomic_load_explicit(
                                &transport->connection_session_epoch,
                                memory_order_acquire)) {
        return false;
    }
    wallpaper_ble_stamp_t stamp;
    if (!wallpaper_ble_fence_stamp_current(
            &transport->fence, connection_generation,
            connection_handle, &stamp)) {
        return false;
    }
    event->transport_generation = stamp.transport_generation;
    event->session_epoch = stamp.session_epoch;
    event->connection_incarnation =
        stamp.connection_incarnation;
    return true;
}

static bool stamp_bound_gap_event(
    const wallpaper_ble_callback_context_t *callback_context,
    uint16_t connection_handle, wallpaper_ble_event_t *event)
{
    if (callback_context == NULL || event == NULL ||
        callback_context->connection_incarnation == 0U) {
        return false;
    }
    wallpaper_ble_transport_t *transport =
        callback_context->transport;
    const wallpaper_ble_stamp_t stamp = {
        .session_epoch = callback_context->session_epoch,
        .connection_incarnation =
            callback_context->connection_incarnation,
        .transport_generation =
            callback_context->transport_generation,
        .connection_handle = connection_handle,
    };
    if (transport == NULL ||
        !wallpaper_ble_fence_is_current(
            &transport->fence, stamp)) {
        return false;
    }
    event->session_epoch = stamp.session_epoch;
    event->connection_incarnation =
        stamp.connection_incarnation;
    event->transport_generation =
        stamp.transport_generation;
    return true;
}

static void record_callback_overflow(
    wallpaper_ble_transport_t *transport,
    uint32_t transport_generation)
{
    (void)wallpaper_ble_fence_record_overflow(
        &transport->fence, transport_generation);
}

static bool latch_authentication_failure(
    wallpaper_ble_transport_t *transport,
    const wallpaper_ble_event_t *event)
{
    bool accepted = false;
    portENTER_CRITICAL(&transport->authorization_lock);
    const bool current_authorization =
        event->session_epoch != 0U &&
        event->session_epoch == atomic_load_explicit(
            &transport->active_session_epoch,
            memory_order_acquire) &&
        event->transport_generation == atomic_load_explicit(
            &transport->transport_generation,
            memory_order_acquire) &&
        transport->authorized_peer_valid &&
        transport->authorized_stamp.session_epoch ==
            event->session_epoch &&
        transport->authorized_stamp.connection_incarnation ==
            event->connection_incarnation &&
        transport->authorized_stamp.transport_generation ==
            event->transport_generation &&
        transport->authorized_stamp.connection_handle ==
            event->connection_handle;
    if (current_authorization &&
        (!transport->authentication_failure_pending ||
         transport->pending_authentication_failure_stamp.session_epoch !=
             event->session_epoch ||
         transport->pending_authentication_failure_stamp
                 .transport_generation !=
             event->transport_generation)) {
        transport->pending_authentication_failure_stamp =
            (wallpaper_ble_stamp_t){
                .session_epoch = event->session_epoch,
                .connection_incarnation =
                    event->connection_incarnation,
                .transport_generation =
                    event->transport_generation,
                .connection_handle = event->connection_handle,
            };
        transport->pending_authentication_failure_peer =
            transport->authorized_peer;
        transport->authentication_failure_pending = true;
    }
    accepted = current_authorization;
    portEXIT_CRITICAL(&transport->authorization_lock);
    return accepted;
}

static void clear_authentication_failure_latch(
    wallpaper_ble_transport_t *transport)
{
    portENTER_CRITICAL(&transport->authorization_lock);
    memset(
        &transport->pending_authentication_failure_stamp, 0,
        sizeof(transport->pending_authentication_failure_stamp));
    memset(
        &transport->pending_authentication_failure_peer, 0,
        sizeof(transport->pending_authentication_failure_peer));
    transport->authentication_failure_pending = false;
    portEXIT_CRITICAL(&transport->authorization_lock);
}

static bool take_authentication_failure_latch(
    wallpaper_ble_transport_t *transport,
    uint64_t expected_session_epoch, uint32_t generation,
    wallpaper_ble_event_t *event)
{
    wallpaper_ble_stamp_t stamp = {0};
    wallpaper_owner_identity_t peer = {0};
    bool available;
    portENTER_CRITICAL(&transport->authorization_lock);
    available = transport->authentication_failure_pending;
    if (available) {
        stamp = transport->pending_authentication_failure_stamp;
        peer = transport->pending_authentication_failure_peer;
        memset(
            &transport->pending_authentication_failure_stamp, 0,
            sizeof(transport->pending_authentication_failure_stamp));
        memset(
            &transport->pending_authentication_failure_peer, 0,
            sizeof(transport->pending_authentication_failure_peer));
        transport->authentication_failure_pending = false;
    }
    portEXIT_CRITICAL(&transport->authorization_lock);
    if (!available ||
        stamp.session_epoch != expected_session_epoch ||
        stamp.transport_generation != generation) {
        return false;
    }
    memset(event, 0, sizeof(*event));
    event->type = WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED;
    event->connection_handle = stamp.connection_handle;
    event->session_epoch = stamp.session_epoch;
    event->connection_incarnation = stamp.connection_incarnation;
    event->transport_generation = stamp.transport_generation;
    event->peer = peer;
    return true;
}

static bool peer_from_descriptor(
    const struct ble_gap_conn_desc *descriptor,
    wallpaper_owner_identity_t *peer,
    wallpaper_owner_security_t *security)
{
    if (descriptor == NULL || peer == NULL || security == NULL) {
        return false;
    }
    memset(peer, 0, sizeof(*peer));
    peer->length = 7U;
    peer->bytes[0] = descriptor->peer_id_addr.type;
    memcpy(&peer->bytes[1], descriptor->peer_id_addr.val, 6U);
    *security = (wallpaper_owner_security_t){
        .encrypted = descriptor->sec_state.encrypted != 0U,
        .authenticated = descriptor->sec_state.authenticated != 0U,
        .bonded = descriptor->sec_state.bonded != 0U,
        /*
         * The pinned runtime is configured SC-only. NimBLE's connection
         * descriptor does not expose a separate SC bit, so an authenticated
         * bonded encrypted link under that runtime is necessarily SC.
         */
        .secure_connections =
            descriptor->sec_state.encrypted != 0U &&
            descriptor->sec_state.authenticated != 0U &&
            descriptor->sec_state.bonded != 0U,
    };
    return true;
}

static bool connection_is_authorized(
    wallpaper_ble_transport_t *transport,
    const wallpaper_ble_event_t *event)
{
    if (transport == NULL || event == NULL) {
        return false;
    }
    const wallpaper_ble_stamp_t stamp = {
        .session_epoch = event->session_epoch,
        .connection_incarnation = event->connection_incarnation,
        .transport_generation = event->transport_generation,
        .connection_handle = event->connection_handle,
    };
    if (!wallpaper_ble_fence_is_authorized(
            &transport->fence, stamp)) {
        return false;
    }
    bool matches;
    portENTER_CRITICAL(&transport->authorization_lock);
    matches = transport->authorized_peer_valid &&
              transport->authorized_peer.length ==
                  event->peer.length &&
              memcmp(
                  transport->authorized_peer.bytes,
                  event->peer.bytes, event->peer.length) == 0;
    portEXIT_CRITICAL(&transport->authorization_lock);
    return matches;
}

static void clear_authorization(
    wallpaper_ble_transport_t *transport)
{
    atomic_store_explicit(
        &transport->authorized_connection_handle,
        BLE_HS_CONN_HANDLE_NONE, memory_order_release);
    portENTER_CRITICAL(&transport->authorization_lock);
    memset(
        &transport->authorized_stamp, 0,
        sizeof(transport->authorized_stamp));
    memset(
        &transport->authorized_peer, 0,
        sizeof(transport->authorized_peer));
    transport->authorized_peer_valid = false;
    transport->status_notify_subscribed = false;
    transport->storage_info_notify_subscribed = false;
    portEXIT_CRITICAL(&transport->authorization_lock);
}

static void release_all_callback_contexts_after_host_stop(
    wallpaper_ble_transport_t *transport)
{
    portENTER_CRITICAL(&transport->callback_context_lock);
    memset(transport->callback_contexts, 0,
           sizeof(transport->callback_contexts));
    portEXIT_CRITICAL(&transport->callback_context_lock);
}

static bool mark_callback_stop_connect_entry(
    wallpaper_ble_callback_context_t *context,
    uint32_t generation)
{
    if (context == NULL || context->transport == NULL) {
        return false;
    }
    wallpaper_ble_transport_t *transport = context->transport;
    bool marked = false;
    portENTER_CRITICAL(&transport->callback_context_lock);
    if (context->in_use &&
        context->transport_generation == generation &&
        !context->stop_connect_entered) {
        context->stop_connect_entered = true;
        marked = true;
    }
    portEXIT_CRITICAL(&transport->callback_context_lock);
    return marked;
}

static bool transfer_stop_connect_entry(
    wallpaper_ble_callback_context_t *source,
    wallpaper_ble_callback_context_t *destination,
    uint32_t generation)
{
    if (source == NULL || destination == NULL ||
        source->transport == NULL ||
        source->transport != destination->transport) {
        return false;
    }
    wallpaper_ble_transport_t *transport = source->transport;
    bool transferred = false;
    portENTER_CRITICAL(&transport->callback_context_lock);
    if (source->in_use && destination->in_use &&
        source->transport_generation == generation &&
        destination->transport_generation == generation &&
        source->stop_connect_entered &&
        !destination->stop_connect_entered) {
        source->stop_connect_entered = false;
        destination->stop_connect_entered = true;
        transferred = true;
    }
    portEXIT_CRITICAL(&transport->callback_context_lock);
    return transferred;
}

static void release_callback_context_and_stop_connect(
    wallpaper_ble_callback_context_t *context,
    uint32_t generation)
{
    if (context == NULL || context->transport == NULL) {
        return;
    }
    wallpaper_ble_transport_t *transport = context->transport;
    bool stop_connect_entered = false;
    portENTER_CRITICAL(&transport->callback_context_lock);
    if (context->in_use &&
        context->transport_generation == generation) {
        stop_connect_entered = context->stop_connect_entered;
        memset(context, 0, sizeof(*context));
    }
    portEXIT_CRITICAL(&transport->callback_context_lock);
    if (stop_connect_entered) {
        (void)wallpaper_ble_stop_quiescence_connect_exit(
            &transport->stop_quiescence, generation);
    }
}

static void clear_rebind_subscription(
    wallpaper_ble_transport_t *transport)
{
    portENTER_CRITICAL(&transport->authorization_lock);
    transport->rebind_notify_subscribed = false;
    portEXIT_CRITICAL(&transport->authorization_lock);
}

static bool snapshot_authorized_notification(
    wallpaper_ble_transport_t *transport,
    wallpaper_ble_stamp_t *stamp,
    wallpaper_owner_identity_t *peer, bool storage_info)
{
    bool valid;
    portENTER_CRITICAL(&transport->authorization_lock);
    valid = transport->authorized_peer_valid &&
            (storage_info
                 ? transport->storage_info_notify_subscribed
                 : transport->status_notify_subscribed);
    if (valid) {
        *stamp = transport->authorized_stamp;
        *peer = transport->authorized_peer;
    }
    portEXIT_CRITICAL(&transport->authorization_lock);
    return valid;
}

static int append_storage_info_value(
    wallpaper_ble_transport_t *transport, struct os_mbuf *output)
{
    uint8_t value[WALLPAPER_STORAGE_INFO_BYTES];
    bool valid;
    portENTER_CRITICAL(&transport->storage_info_lock);
    valid = transport->storage_info_valid;
    if (valid) {
        memcpy(value, transport->storage_info_value, sizeof(value));
    }
    portEXIT_CRITICAL(&transport->storage_info_lock);
    if (!valid) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    return os_mbuf_append(output, value, sizeof(value)) == 0
               ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static bool peer_identity_equal(
    wallpaper_owner_identity_t left,
    wallpaper_owner_identity_t right)
{
    return left.length == right.length &&
           left.length <= sizeof(left.bytes) &&
           memcmp(left.bytes, right.bytes, left.length) == 0;
}

static bool rebind_candidates_equal(
    const wallpaper_rebind_candidate_t *left,
    const wallpaper_rebind_candidate_t *right)
{
    return left != NULL && right != NULL &&
           left->session_epoch == right->session_epoch &&
           left->connection_incarnation ==
               right->connection_incarnation &&
           left->transport_generation ==
               right->transport_generation &&
           left->connection_handle == right->connection_handle &&
           peer_identity_equal(left->peer, right->peer);
}

static bool rebind_candidate_stamps_equal(
    const wallpaper_rebind_candidate_t *left,
    const wallpaper_rebind_candidate_t *right)
{
    return left != NULL && right != NULL &&
           left->session_epoch == right->session_epoch &&
           left->connection_incarnation == right->connection_incarnation &&
           left->transport_generation == right->transport_generation &&
           left->connection_handle == right->connection_handle;
}

static bool candidate_matches_current_fence(
    const wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *candidate,
    wallpaper_owner_identity_t descriptor_peer)
{
    if (transport == NULL || candidate == NULL ||
        candidate->peer.length != 7U || descriptor_peer.length != 7U) {
        return false;
    }
    const wallpaper_ble_stamp_t stamp = {
        .session_epoch = candidate->session_epoch,
        .connection_incarnation = candidate->connection_incarnation,
        .transport_generation = candidate->transport_generation,
        .connection_handle = candidate->connection_handle,
    };
    return candidate->connection_handle != BLE_HS_CONN_HANDLE_NONE &&
           candidate->connection_handle == atomic_load_explicit(
               &transport->connection_handle, memory_order_acquire) &&
           candidate->transport_generation == atomic_load_explicit(
               &transport->connection_generation, memory_order_acquire) &&
           candidate->session_epoch == atomic_load_explicit(
               &transport->connection_session_epoch,
               memory_order_acquire) &&
           candidate->session_epoch == atomic_load_explicit(
               &transport->active_session_epoch, memory_order_acquire) &&
           candidate->transport_generation == atomic_load_explicit(
               &transport->transport_generation, memory_order_acquire) &&
           wallpaper_ble_fence_is_current(&transport->fence, stamp) &&
           peer_identity_equal(candidate->peer, descriptor_peer) &&
           candidate->connection_handle == atomic_load_explicit(
               &transport->connection_handle, memory_order_acquire) &&
           candidate->transport_generation == atomic_load_explicit(
               &transport->connection_generation, memory_order_acquire) &&
           candidate->session_epoch == atomic_load_explicit(
               &transport->connection_session_epoch,
               memory_order_acquire);
}

static uint16_t invalidate_connection_candidate(
    wallpaper_ble_transport_t *transport)
{
    portENTER_CRITICAL(&transport->candidate_lock);
    const uint16_t connection_handle = atomic_exchange_explicit(
        &transport->connection_handle, BLE_HS_CONN_HANDLE_NONE,
        memory_order_acq_rel);
    memset(
        &transport->candidate_passkey, 0,
        sizeof(transport->candidate_passkey));
    portEXIT_CRITICAL(&transport->candidate_lock);
    return connection_handle;
}

static bool invalidate_expected_connection_candidate(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *expected_candidate,
    wallpaper_owner_identity_t descriptor_peer)
{
    bool invalidated = false;
    portENTER_CRITICAL(&transport->candidate_lock);
    if (candidate_matches_current_fence(
            transport, expected_candidate, descriptor_peer)) {
        atomic_store_explicit(
            &transport->connection_handle, BLE_HS_CONN_HANDLE_NONE,
            memory_order_release);
        memset(
            &transport->candidate_passkey, 0,
            sizeof(transport->candidate_passkey));
        invalidated = true;
    }
    portEXIT_CRITICAL(&transport->candidate_lock);
    return invalidated;
}

static wallpaper_rebind_candidate_t candidate_from_event(
    const wallpaper_ble_event_t *event)
{
    return (wallpaper_rebind_candidate_t){
        .session_epoch = event->session_epoch,
        .connection_incarnation = event->connection_incarnation,
        .transport_generation = event->transport_generation,
        .connection_handle = event->connection_handle,
        .peer = event->peer,
    };
}

static void clear_stop_tracking_for_generation(
    wallpaper_ble_transport_t *transport, uint32_t generation)
{
    portENTER_CRITICAL(&transport->disconnect_recovery_lock);
    if (transport->disconnect_stop_intent_valid &&
        transport->disconnect_stop_candidate.transport_generation ==
            generation) {
        memset(&transport->disconnect_stop_candidate, 0,
               sizeof(transport->disconnect_stop_candidate));
        transport->disconnect_stop_intent_valid = false;
    }
    portENTER_CRITICAL(&transport->candidate_lock);
    if (transport->live_connection_candidate_valid &&
        transport->live_connection_candidate.transport_generation ==
            generation) {
        memset(&transport->live_connection_candidate, 0,
               sizeof(transport->live_connection_candidate));
        transport->live_connection_candidate_valid = false;
    }
    if (transport->queued_connected_candidate_valid &&
        transport->queued_connected_candidate.transport_generation ==
            generation) {
        memset(&transport->queued_connected_candidate, 0,
               sizeof(transport->queued_connected_candidate));
        transport->queued_connected_candidate_valid = false;
    }
    portEXIT_CRITICAL(&transport->candidate_lock);
    portEXIT_CRITICAL(&transport->disconnect_recovery_lock);
}

static bool record_connected_candidate(
    wallpaper_ble_transport_t *transport,
    const wallpaper_ble_event_t *event)
{
    const wallpaper_rebind_candidate_t candidate =
        candidate_from_event(event);
    bool recorded = false;
    portENTER_CRITICAL(&transport->disconnect_recovery_lock);
    portENTER_CRITICAL(&transport->candidate_lock);
    if (candidate.session_epoch != 0U &&
        candidate.connection_incarnation != 0U &&
        candidate.connection_handle != BLE_HS_CONN_HANDLE_NONE &&
        candidate.peer.length == 7U &&
        candidate.session_epoch == atomic_load_explicit(
            &transport->active_session_epoch, memory_order_acquire) &&
        candidate.transport_generation == atomic_load_explicit(
            &transport->transport_generation, memory_order_acquire)) {
        transport->live_connection_candidate = candidate;
        transport->live_connection_candidate_valid = true;
        transport->queued_connected_candidate = candidate;
        transport->queued_connected_candidate_valid = true;
        recorded = true;
    }
    portEXIT_CRITICAL(&transport->candidate_lock);
    portEXIT_CRITICAL(&transport->disconnect_recovery_lock);
    return recorded;
}

static void clear_queued_connected_candidate(
    wallpaper_ble_transport_t *transport,
    const wallpaper_ble_event_t *event)
{
    const wallpaper_rebind_candidate_t candidate =
        candidate_from_event(event);
    portENTER_CRITICAL(&transport->disconnect_recovery_lock);
    portENTER_CRITICAL(&transport->candidate_lock);
    if (transport->queued_connected_candidate_valid &&
        rebind_candidates_equal(
            &transport->queued_connected_candidate, &candidate)) {
        memset(&transport->queued_connected_candidate, 0,
               sizeof(transport->queued_connected_candidate));
        transport->queued_connected_candidate_valid = false;
    }
    portEXIT_CRITICAL(&transport->candidate_lock);
    portEXIT_CRITICAL(&transport->disconnect_recovery_lock);
}

static void clear_live_connection_candidate(
    wallpaper_ble_transport_t *transport,
    const wallpaper_ble_event_t *event)
{
    const wallpaper_rebind_candidate_t candidate =
        candidate_from_event(event);
    portENTER_CRITICAL(&transport->disconnect_recovery_lock);
    portENTER_CRITICAL(&transport->candidate_lock);
    if (transport->live_connection_candidate_valid &&
        rebind_candidates_equal(
            &transport->live_connection_candidate, &candidate)) {
        memset(&transport->live_connection_candidate, 0,
               sizeof(transport->live_connection_candidate));
        transport->live_connection_candidate_valid = false;
    }
    portEXIT_CRITICAL(&transport->candidate_lock);
    portEXIT_CRITICAL(&transport->disconnect_recovery_lock);
}

static void abort_advertising_start(
    void *ctx, uint32_t generation);

static void clear_pending_disconnect_event_locked(
    wallpaper_ble_transport_t *transport, uint32_t generation)
{
    if (wallpaper_ble_disconnect_delivery_clear(
            &transport->disconnect_delivery, generation)) {
        memset(&transport->pending_disconnect_event, 0,
               sizeof(transport->pending_disconnect_event));
    }
}

static void clear_pending_disconnect_event(
    wallpaper_ble_transport_t *transport, uint32_t generation)
{
    portENTER_CRITICAL(&transport->disconnect_recovery_lock);
    clear_pending_disconnect_event_locked(transport, generation);
    portEXIT_CRITICAL(&transport->disconnect_recovery_lock);
}

static void hold_disconnect_recovery(
    wallpaper_ble_transport_t *transport,
    const wallpaper_ble_event_t *event)
{
    const wallpaper_rebind_candidate_t candidate =
        candidate_from_event(event);
    bool held = false;
    bool advertising_was_active = false;
    wallpaper_ble_recovery_hold_result_t readiness_hold =
        WALLPAPER_BLE_RECOVERY_HOLD_FAILED;
    portENTER_CRITICAL(&transport->disconnect_recovery_lock);
    if (!wallpaper_ble_disconnect_recovery_is_held(
            &transport->disconnect_recovery)) {
        transport->disconnect_recovery_candidate = candidate;
        if (wallpaper_ble_disconnect_recovery_hold(
                &transport->disconnect_recovery,
                candidate.transport_generation) &&
            wallpaper_ble_disconnect_delivery_begin(
                &transport->disconnect_delivery,
                candidate.transport_generation)) {
            transport->pending_disconnect_event = *event;
        } else {
            memset(&transport->disconnect_recovery_candidate, 0,
                   sizeof(transport->disconnect_recovery_candidate));
        }
    }
    held = wallpaper_ble_disconnect_recovery_is_held(
        &transport->disconnect_recovery) &&
        wallpaper_ble_disconnect_recovery_generation(
            &transport->disconnect_recovery) ==
            candidate.transport_generation;
    if (held) {
        readiness_hold =
            wallpaper_ble_transport_readiness_recovery_hold(
            &transport->advertising_readiness,
            candidate.transport_generation,
            &advertising_was_active);
    }
    portEXIT_CRITICAL(&transport->disconnect_recovery_lock);
    if (advertising_was_active) {
        abort_advertising_start(
            transport, candidate.transport_generation);
    }
    if (held &&
        readiness_hold == WALLPAPER_BLE_RECOVERY_HOLD_FAILED) {
        /* Valid stamped callbacks cannot reach this; stop any live attempt. */
        abort_advertising_start(
            transport, candidate.transport_generation);
        ESP_LOGE(k_tag, "disconnect readiness hold failed closed");
    } else if (readiness_hold ==
               WALLPAPER_BLE_RECOVERY_HOLD_FAIL_CLOSED) {
        ESP_LOGE(k_tag, "disconnect fenced readiness generation rollover");
    }
}

static void complete_pending_disconnect_event_enqueue(
    wallpaper_ble_transport_t *transport,
    const wallpaper_ble_event_t *event, bool queued)
{
    const wallpaper_rebind_candidate_t candidate =
        candidate_from_event(event);
    portENTER_CRITICAL(&transport->disconnect_recovery_lock);
    if (wallpaper_ble_disconnect_recovery_is_held(
            &transport->disconnect_recovery) &&
        rebind_candidates_equal(
            &transport->disconnect_recovery_candidate,
            &candidate)) {
        (void)wallpaper_ble_disconnect_delivery_producer_complete(
            &transport->disconnect_delivery,
            candidate.transport_generation, queued);
    }
    portEXIT_CRITICAL(&transport->disconnect_recovery_lock);
}

static bool consume_queued_disconnect_event(
    wallpaper_ble_transport_t *transport,
    const wallpaper_ble_event_t *event)
{
    const wallpaper_rebind_candidate_t candidate =
        candidate_from_event(event);
    bool consumed = false;
    portENTER_CRITICAL(&transport->disconnect_recovery_lock);
    const wallpaper_rebind_candidate_t pending_candidate =
        candidate_from_event(&transport->pending_disconnect_event);
    if (event->type == WALLPAPER_BLE_EVENT_DISCONNECTED &&
        rebind_candidates_equal(
            &pending_candidate,
            &candidate) &&
        wallpaper_ble_disconnect_recovery_is_held(
            &transport->disconnect_recovery) &&
        rebind_candidates_equal(
            &transport->disconnect_recovery_candidate,
            &candidate) &&
        !(transport->last_acknowledged_disconnect_valid &&
          rebind_candidates_equal(
              &transport->last_acknowledged_disconnect,
              &candidate))) {
        consumed =
            wallpaper_ble_disconnect_delivery_consume_queued(
                &transport->disconnect_delivery,
                candidate.transport_generation);
    }
    portEXIT_CRITICAL(&transport->disconnect_recovery_lock);
    return consumed;
}

static bool take_pending_disconnect_event(
    wallpaper_ble_transport_t *transport,
    uint64_t expected_session_epoch, uint32_t generation,
    wallpaper_ble_event_t *event)
{
    bool taken = false;
    portENTER_CRITICAL(&transport->disconnect_recovery_lock);
    const wallpaper_rebind_candidate_t pending_candidate =
        candidate_from_event(&transport->pending_disconnect_event);
    if (transport->pending_disconnect_event.type ==
            WALLPAPER_BLE_EVENT_DISCONNECTED &&
        transport->pending_disconnect_event.session_epoch ==
            expected_session_epoch &&
        transport->pending_disconnect_event.transport_generation ==
            generation &&
        wallpaper_ble_disconnect_recovery_is_held(
            &transport->disconnect_recovery) &&
        wallpaper_ble_disconnect_recovery_generation(
            &transport->disconnect_recovery) == generation &&
        rebind_candidates_equal(
            &transport->disconnect_recovery_candidate,
            &pending_candidate) &&
        !(transport->last_acknowledged_disconnect_valid &&
          rebind_candidates_equal(
              &transport->last_acknowledged_disconnect,
              &pending_candidate)) &&
        wallpaper_ble_disconnect_delivery_take_pending(
            &transport->disconnect_delivery, generation)) {
        *event = transport->pending_disconnect_event;
        taken = true;
    }
    portEXIT_CRITICAL(&transport->disconnect_recovery_lock);
    return taken;
}

static bool candidate_matches_event(
    const wallpaper_rebind_candidate_t *candidate,
    const wallpaper_ble_event_t *event)
{
    if (candidate == NULL || event == NULL) {
        return false;
    }
    const wallpaper_rebind_candidate_t stamped =
        candidate_from_event(event);
    return rebind_candidates_equal(candidate, &stamped);
}

static bool candidate_matches_current_connection(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *candidate)
{
    if (transport == NULL || candidate == NULL ||
        candidate->peer.length != 7U) {
        return false;
    }
    wallpaper_ble_event_t event = {
        .connection_handle = candidate->connection_handle,
    };
    struct ble_gap_conn_desc descriptor;
    wallpaper_owner_security_t security;
    return stamp_connection_event(
               transport, candidate->connection_handle, &event) &&
           ble_gap_conn_find(
               candidate->connection_handle, &descriptor) == 0 &&
           peer_from_descriptor(
               &descriptor, &event.peer, &security) &&
           candidate_matches_event(candidate, &event);
}

static bool snapshot_candidate_passkey(
    wallpaper_ble_transport_t *transport,
    const wallpaper_ble_event_t *event, uint64_t now_ms,
    wallpaper_ble_candidate_passkey_t *snapshot)
{
    if (transport == NULL || event == NULL || snapshot == NULL) {
        return false;
    }
    bool valid;
    portENTER_CRITICAL(&transport->candidate_lock);
    valid = transport->candidate_passkey.armed &&
            transport->candidate_passkey.deadline_ms != 0U &&
            now_ms < transport->candidate_passkey.deadline_ms &&
            candidate_matches_event(
                &transport->candidate_passkey.candidate, event);
    if (valid) {
        *snapshot = transport->candidate_passkey;
    }
    portEXIT_CRITICAL(&transport->candidate_lock);
    return valid;
}

static bool snapshot_rebind_notification(
    wallpaper_ble_transport_t *transport,
    wallpaper_ble_stamp_t *stamp)
{
    if (transport == NULL || stamp == NULL) {
        return false;
    }
    bool subscribed;
    portENTER_CRITICAL(&transport->authorization_lock);
    subscribed = transport->rebind_notify_subscribed;
    portEXIT_CRITICAL(&transport->authorization_lock);
    const uint16_t connection_handle = atomic_load_explicit(
        &transport->connection_handle, memory_order_acquire);
    return subscribed &&
           snapshot_connection_callback_context(
               transport, connection_handle, stamp) &&
           wallpaper_ble_fence_is_current(&transport->fence, *stamp);
}

static int append_status_value(
    wallpaper_ble_transport_t *transport, struct os_mbuf *output)
{
    uint8_t value[32];
    uint16_t length;
    portENTER_CRITICAL(&transport->status_lock);
    length = transport->status_length;
    memcpy(value, transport->status_value, length);
    portEXIT_CRITICAL(&transport->status_lock);
    return os_mbuf_append(output, value, length) == 0
               ? 0
               : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static int append_device_info(struct os_mbuf *output)
{
    const size_t length = strlen(k_device_info);
    return os_mbuf_append(output, k_device_info, length) == 0
               ? 0
               : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static int append_capabilities_value(
    wallpaper_ble_transport_t *transport, struct os_mbuf *output)
{
    return os_mbuf_append(
               output, transport->capabilities_value,
               sizeof(transport->capabilities_value)) == 0
               ? 0
               : BLE_ATT_ERR_INSUFFICIENT_RES;
}

int wallpaper_ble_gatt_access_callback(
    uint16_t connection_handle, uint16_t attribute_handle,
    struct ble_gatt_access_ctxt *context, void *arg)
{
    (void)attribute_handle;
    wallpaper_ble_transport_t *transport = s_transport;
    const uintptr_t characteristic = (uintptr_t)arg;
    if (transport == NULL || context == NULL) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    struct ble_gap_conn_desc descriptor;
    wallpaper_ble_event_t event_value = {0};
    event_value.connection_handle = connection_handle;

    if (characteristic == 7U) {
        if (context->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
            return BLE_ATT_ERR_REQ_NOT_SUPPORTED;
        }
        const uint16_t length = OS_MBUF_PKTLEN(context->om);
        if (length != WALLPAPER_REBIND_REQUEST_BYTES) {
            return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        }
        if (!stamp_connection_event(
                transport, connection_handle, &event_value) ||
            ble_gap_conn_find(connection_handle, &descriptor) != 0 ||
            !peer_from_descriptor(
                &descriptor, &event_value.peer,
                &event_value.security)) {
            return BLE_ATT_ERR_UNLIKELY;
        }
        event_value.type = WALLPAPER_BLE_EVENT_REBIND_FRAME;
        if (ble_hs_mbuf_to_flat(
                context->om, event_value.frame,
                WALLPAPER_REBIND_REQUEST_BYTES,
                &event_value.frame_length) != 0 ||
            event_value.frame_length !=
                WALLPAPER_REBIND_REQUEST_BYTES) {
            return BLE_ATT_ERR_UNLIKELY;
        }
        if (xQueueSend(
                transport->event_queue, &event_value, 0) != pdTRUE) {
            record_callback_overflow(
                transport, event_value.transport_generation);
            return BLE_ATT_ERR_INSUFFICIENT_RES;
        }
        return 0;
    }

    if (!stamp_connection_event(
            transport, connection_handle, &event_value) ||
        ble_gap_conn_find(connection_handle, &descriptor) != 0 ||
        !peer_from_descriptor(
            &descriptor, &event_value.peer, &event_value.security) ||
        !event_value.security.encrypted ||
        !event_value.security.authenticated) {
        return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
    }
    if (!connection_is_authorized(transport, &event_value)) {
        return BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
    }

    if (context->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        if (characteristic == 3U) {
            event_value.type = WALLPAPER_BLE_EVENT_CONNECTED;
            if (xQueueSend(
                    transport->event_queue, &event_value, 0) != pdTRUE) {
                record_callback_overflow(
                    transport, event_value.transport_generation);
            }
            return append_status_value(transport, context->om);
        }
        if (characteristic == 4U) {
            event_value.type = WALLPAPER_BLE_EVENT_CONNECTED;
            if (xQueueSend(
                    transport->event_queue, &event_value, 0) != pdTRUE) {
                record_callback_overflow(
                    transport, event_value.transport_generation);
            }
            return append_device_info(context->om);
        }
        if (characteristic == 5U) {
            event_value.type = WALLPAPER_BLE_EVENT_CONNECTED;
            if (xQueueSend(
                    transport->event_queue, &event_value, 0) != pdTRUE) {
                record_callback_overflow(
                    transport, event_value.transport_generation);
            }
            return append_capabilities_value(transport, context->om);
        }
        if (characteristic == 6U) {
            event_value.type = WALLPAPER_BLE_EVENT_CONNECTED;
            if (xQueueSend(
                    transport->event_queue, &event_value, 0) != pdTRUE) {
                record_callback_overflow(
                    transport, event_value.transport_generation);
            }
            return append_storage_info_value(transport, context->om);
        }
        return BLE_ATT_ERR_REQ_NOT_SUPPORTED;
    }
    if (context->op != BLE_GATT_ACCESS_OP_WRITE_CHR ||
        (characteristic != 1U && characteristic != 2U)) {
        return BLE_ATT_ERR_REQ_NOT_SUPPORTED;
    }

    const uint16_t length = OS_MBUF_PKTLEN(context->om);
    if (length == 0U ||
        length > WALLPAPER_BLE_CALLBACK_MAX_FRAME_BYTES) {
        record_callback_overflow(
            transport, event_value.transport_generation);
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    event_value.type = characteristic == 1U
                           ? WALLPAPER_BLE_EVENT_CONTROL_FRAME
                           : WALLPAPER_BLE_EVENT_DATA_FRAME;
    if (ble_hs_mbuf_to_flat(
            context->om, event_value.frame, sizeof(event_value.frame),
            &event_value.frame_length) != 0 ||
        event_value.frame_length != length) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    event_value.wire_header_recognized =
        wallpaper_protocol_inspect_header(
            event_value.frame, event_value.frame_length,
            &event_value.wire_header);
    if (xQueueSend(transport->event_queue, &event_value, 0) != pdTRUE) {
        record_callback_overflow(
            transport, event_value.transport_generation);
        return BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    return 0;
}

static bool attempt_advertising_start(
    void *ctx, uint32_t generation);
static void abort_advertising_start(
    void *ctx, uint32_t generation);
static void before_advertising_active_commit(
    void *ctx, uint32_t generation);
static wallpaper_ble_advertising_result_t
dispatch_advertising_start(
    wallpaper_ble_transport_t *transport, uint32_t generation);
static void finish_disconnect_notification_recovery(
    wallpaper_ble_transport_t *transport, uint32_t generation);
static void complete_acknowledged_disconnect_recovery(
    wallpaper_ble_transport_t *transport, uint32_t generation);

int wallpaper_ble_gap_event_callback(
    struct ble_gap_event *event, void *arg)
{
    wallpaper_ble_callback_context_t *callback_context = arg;
    wallpaper_ble_transport_t *transport =
        callback_context == NULL
            ? NULL : callback_context->transport;
    const uint32_t callback_generation =
        callback_context == NULL
            ? 0U : callback_context->transport_generation;
    const uint64_t callback_incarnation =
        callback_context == NULL
            ? 0U : callback_context->connection_incarnation;
    if (transport == NULL || event == NULL ||
        !callback_context->in_use) {
        return 0;
    }
    wallpaper_ble_event_t event_value = {0};

    if (event->type == BLE_GAP_EVENT_CONNECT) {
        if (event->connect.status == 0) {
            const wallpaper_ble_stop_connect_entry_t stop_entry =
                wallpaper_ble_stop_quiescence_connect_enter(
                    &transport->stop_quiescence,
                    callback_generation);
            if (stop_entry == WALLPAPER_BLE_STOP_CONNECT_STALE ||
                stop_entry == WALLPAPER_BLE_STOP_CONNECT_SEALED) {
                const int termination_result = ble_gap_terminate(
                    event->connect.conn_handle,
                    BLE_ERR_REM_USER_CONN_TERM);
                if (termination_result == BLE_HS_ENOTCONN) {
                    release_callback_context(callback_context);
                }
                return 0;
            }
            if (!mark_callback_stop_connect_entry(
                    callback_context, callback_generation)) {
                const int termination_result = ble_gap_terminate(
                    event->connect.conn_handle,
                    BLE_ERR_REM_USER_CONN_TERM);
                if (termination_result == BLE_HS_ENOTCONN) {
                    (void)wallpaper_ble_stop_quiescence_connect_exit(
                        &transport->stop_quiescence,
                        callback_generation);
                    release_callback_context(callback_context);
                }
                return 0;
            }
            event_value.type = WALLPAPER_BLE_EVENT_CONNECTED;
            event_value.connection_handle = event->connect.conn_handle;
            struct ble_gap_conn_desc descriptor;
            if (ble_gap_conn_find(
                    event->connect.conn_handle, &descriptor) != 0 ||
                !peer_from_descriptor(
                    &descriptor, &event_value.peer,
                    &event_value.security)) {
                const int termination_result = ble_gap_terminate(
                    event->connect.conn_handle,
                    BLE_ERR_REM_USER_CONN_TERM);
                if (termination_result == BLE_HS_ENOTCONN) {
                    release_callback_context_and_stop_connect(
                        callback_context, callback_generation);
                }
                return 0;
            }
            if (!stamp_gap_event(
                    transport, callback_generation, &event_value)) {
                const int termination_result = ble_gap_terminate(
                    event->connect.conn_handle,
                    BLE_ERR_REM_USER_CONN_TERM);
                if (termination_result == BLE_HS_ENOTCONN) {
                    release_callback_context_and_stop_connect(
                        callback_context, callback_generation);
                }
                return 0;
            }
            wallpaper_ble_stamp_t connection_stamp;
            if (!wallpaper_ble_fence_connect(
                    &transport->fence, callback_generation,
                    event->connect.conn_handle,
                    &connection_stamp)) {
                const int termination_result = ble_gap_terminate(
                    event->connect.conn_handle,
                    BLE_ERR_REM_USER_CONN_TERM);
                if (termination_result == BLE_HS_ENOTCONN) {
                    release_callback_context_and_stop_connect(
                        callback_context, callback_generation);
                }
                return 0;
            }
            wallpaper_ble_callback_context_t *connection_context =
                acquire_callback_context(
                    transport, connection_stamp.session_epoch,
                    connection_stamp.transport_generation,
                    connection_stamp.connection_incarnation,
                    connection_stamp.connection_handle);
            if (connection_context == NULL ||
                !transfer_stop_connect_entry(
                    callback_context, connection_context,
                    callback_generation) ||
                ble_gap_set_event_cb(
                     event->connect.conn_handle,
                     wallpaper_ble_gap_event_callback,
                     connection_context) != 0) {
                (void)transfer_stop_connect_entry(
                    connection_context, callback_context,
                    callback_generation);
                release_callback_context(connection_context);
                (void)wallpaper_ble_fence_disconnect(
                    &transport->fence, connection_stamp);
                const int termination_result = ble_gap_terminate(
                    event->connect.conn_handle,
                    BLE_ERR_REM_USER_CONN_TERM);
                if (termination_result == BLE_HS_ENOTCONN) {
                    release_callback_context_and_stop_connect(
                        callback_context, callback_generation);
                    if (callback_generation ==
                            wallpaper_ble_transport_generation(
                                transport) &&
                        wallpaper_ble_transport_readiness_status(
                            &transport->advertising_readiness,
                            callback_generation) !=
                            WALLPAPER_BLE_ADVERTISING_FAILED) {
                        (void)wallpaper_ble_transport_readiness_inactive(
                            &transport->advertising_readiness,
                            callback_generation);
                        (void)dispatch_advertising_start(
                            transport, callback_generation);
                    }
                }
                return 0;
            }
            release_callback_context(callback_context);
            event_value.connection_incarnation =
                connection_stamp.connection_incarnation;
            clear_authorization(transport);
            clear_rebind_subscription(transport);
            wallpaper_ble_transport_clear_candidate_passkey(transport);
            atomic_store_explicit(
                &transport->connection_handle,
                event->connect.conn_handle, memory_order_release);
            atomic_store_explicit(
                &transport->connection_generation,
                event_value.transport_generation,
                memory_order_release);
            atomic_store_explicit(
                &transport->connection_session_epoch,
                event_value.session_epoch, memory_order_release);
            const bool connected_recorded =
                record_connected_candidate(transport, &event_value);
            const bool connected_queued = connected_recorded &&
                xQueueSend(
                    transport->event_queue, &event_value, 0) == pdTRUE;
            if (!connected_queued) {
                if (connected_recorded) {
                    clear_queued_connected_candidate(
                        transport, &event_value);
                }
                record_callback_overflow(
                    transport, event_value.transport_generation);
            }
        } else {
            release_callback_context(callback_context);
            if (callback_generation ==
                    atomic_load_explicit(
                        &transport->transport_generation,
                        memory_order_acquire) &&
                wallpaper_ble_transport_readiness_status(
                    &transport->advertising_readiness,
                    callback_generation) !=
                    WALLPAPER_BLE_ADVERTISING_FAILED) {
                (void)wallpaper_ble_transport_readiness_inactive(
                    &transport->advertising_readiness,
                    callback_generation);
                (void)dispatch_advertising_start(
                    transport, callback_generation);
            }
        }
        return 0;
    }
    if (event->type == BLE_GAP_EVENT_IDENTITY_RESOLVED) {
        event_value.type = WALLPAPER_BLE_EVENT_IDENTITY_RESOLVED;
        event_value.connection_handle =
            event->identity_resolved.conn_handle;
        const ble_addr_t *peer_id_addr =
            &event->identity_resolved.peer_id_addr;
        if ((peer_id_addr->type != BLE_ADDR_PUBLIC &&
             peer_id_addr->type != BLE_ADDR_RANDOM) ||
            !stamp_bound_gap_event(
                callback_context, event_value.connection_handle,
                &event_value)) {
            return 0;
        }
        event_value.peer.length = 7U;
        event_value.peer.bytes[0] =
            event->identity_resolved.peer_id_addr.type;
        memcpy(
            &event_value.peer.bytes[1],
            event->identity_resolved.peer_id_addr.val,
            sizeof(event->identity_resolved.peer_id_addr.val));
        if (xQueueSend(transport->event_queue, &event_value, 0) != pdTRUE) {
            record_callback_overflow(
                transport, event_value.transport_generation);
        }
        return 0;
    }
    if (event->type == BLE_GAP_EVENT_ENC_CHANGE) {
        struct ble_gap_conn_desc descriptor;
        event_value.type = WALLPAPER_BLE_EVENT_SECURED;
        event_value.connection_handle = event->enc_change.conn_handle;
        if (!stamp_bound_gap_event(
                callback_context, event_value.connection_handle,
                &event_value)) {
            return 0;
        }
        if (ble_gap_conn_find(
                event->enc_change.conn_handle, &descriptor) != 0 ||
            !peer_from_descriptor(
                &descriptor, &event_value.peer,
                &event_value.security)) {
            return 0;
        }
        if (event->enc_change.status != 0) {
            if (latch_authentication_failure(
                    transport, &event_value)) {
                return 0;
            }
            memset(&event_value.security, 0,
                   sizeof(event_value.security));
        }
        if (xQueueSend(
                transport->event_queue, &event_value, 0) != pdTRUE) {
            record_callback_overflow(
                transport, event_value.transport_generation);
        }
        return 0;
    }
    if (event->type == BLE_GAP_EVENT_DISCONNECT) {
        event_value.type = WALLPAPER_BLE_EVENT_DISCONNECTED;
        event_value.connection_handle =
            event->disconnect.conn.conn_handle;
        if (!stamp_bound_gap_event(
                callback_context, event_value.connection_handle,
                &event_value)) {
            goto disconnect_finally;
        }
        const wallpaper_ble_stamp_t disconnected_stamp = {
            .session_epoch = event_value.session_epoch,
            .connection_incarnation =
                event_value.connection_incarnation,
            .transport_generation =
                event_value.transport_generation,
            .connection_handle = event_value.connection_handle,
        };
        (void)peer_from_descriptor(
            &event->disconnect.conn,
            &event_value.peer, &event_value.security);
        hold_disconnect_recovery(transport, &event_value);
        const bool notify_disconnect_started =
            wallpaper_ble_notify_guard_disconnect_begin(
                &transport->notify_guard);
        (void)invalidate_connection_candidate(transport);
        clear_live_connection_candidate(transport, &event_value);
        clear_authorization(transport);
        clear_rebind_subscription(transport);
        atomic_store_explicit(
            &transport->connection_generation, 0U,
            memory_order_release);
        atomic_store_explicit(
            &transport->connection_session_epoch, 0U,
            memory_order_release);
        (void)wallpaper_ble_fence_disconnect(
            &transport->fence, disconnected_stamp);
        const bool disconnect_queued = xQueueSend(
            transport->event_queue, &event_value, 0) == pdTRUE;
        complete_pending_disconnect_event_enqueue(
            transport, &event_value, disconnect_queued);
        if (!disconnect_queued) {
            record_callback_overflow(
                transport, event_value.transport_generation);
        }
        const bool disconnect_notification_finished =
            notify_disconnect_started &&
            wallpaper_ble_notify_guard_disconnect_finish(
                &transport->notify_guard);
        if (disconnect_notification_finished) {
            finish_disconnect_notification_recovery(
                transport, event_value.transport_generation);
        }
disconnect_finally:
        release_callback_context_and_stop_connect(
            callback_context, callback_generation);
        return 0;
    }
    if (event->type == BLE_GAP_EVENT_SUBSCRIBE) {
        wallpaper_ble_event_t subscribed = {
            .connection_handle = event->subscribe.conn_handle,
        };
        if (event->subscribe.attr_handle ==
                transport->status_value_handle &&
            stamp_bound_gap_event(
                callback_context, subscribed.connection_handle,
                &subscribed)) {
            portENTER_CRITICAL(&transport->authorization_lock);
            transport->status_notify_subscribed =
                event->subscribe.cur_notify != 0U;
            portEXIT_CRITICAL(&transport->authorization_lock);
        } else if (event->subscribe.attr_handle ==
                       transport->storage_info_value_handle &&
                   stamp_bound_gap_event(
                       callback_context, subscribed.connection_handle,
                       &subscribed)) {
            portENTER_CRITICAL(&transport->authorization_lock);
            transport->storage_info_notify_subscribed =
                event->subscribe.cur_notify != 0U;
            portEXIT_CRITICAL(&transport->authorization_lock);
        } else if (event->subscribe.attr_handle ==
                       transport->rebind_value_handle &&
                   stamp_bound_gap_event(
                       callback_context, subscribed.connection_handle,
                       &subscribed)) {
            portENTER_CRITICAL(&transport->authorization_lock);
            transport->rebind_notify_subscribed =
                event->subscribe.cur_notify != 0U;
            portEXIT_CRITICAL(&transport->authorization_lock);
        }
        return 0;
    }
    if (event->type == BLE_GAP_EVENT_PASSKEY_ACTION) {
        event_value.type = WALLPAPER_BLE_EVENT_PASSKEY_DISPLAYED;
        event_value.connection_handle = event->passkey.conn_handle;
        struct ble_gap_conn_desc descriptor;
        if (!stamp_bound_gap_event(
                callback_context, event_value.connection_handle,
                &event_value) ||
            ble_gap_conn_find(
                event_value.connection_handle, &descriptor) != 0 ||
            !peer_from_descriptor(
                &descriptor, &event_value.peer,
                &event_value.security)) {
            return BLE_HS_EAUTHOR;
        }
        const uint64_t now_ms =
            (uint64_t)esp_timer_get_time() / 1000U;
        wallpaper_ble_candidate_passkey_t candidate = {0};
        if (event->passkey.params.action == BLE_SM_IOACT_DISP &&
            snapshot_candidate_passkey(
                transport, &event_value, now_ms, &candidate)) {
            if (xQueueSend(
                    transport->event_queue, &event_value, 0) != pdTRUE) {
                record_callback_overflow(
                    transport, event_value.transport_generation);
                return BLE_HS_ENOMEM;
            }
            struct ble_sm_io input = {
                .action = BLE_SM_IOACT_DISP,
                .passkey = candidate.passkey,
            };
            return ble_sm_inject_io(
                event->passkey.conn_handle, &input);
        }
        return BLE_HS_EAUTHOR;
    }
    if (event->type == BLE_GAP_EVENT_REPEAT_PAIRING) {
        event_value.connection_handle =
            event->repeat_pairing.conn_handle;
        struct ble_gap_conn_desc descriptor;
        if (!stamp_bound_gap_event(
                callback_context, event_value.connection_handle,
                &event_value) ||
            ble_gap_conn_find(
                event_value.connection_handle, &descriptor) != 0 ||
            !peer_from_descriptor(
                &descriptor, &event_value.peer,
                &event_value.security)) {
            return BLE_GAP_REPEAT_PAIRING_IGNORE;
        }
        const uint64_t now_ms =
            (uint64_t)esp_timer_get_time() / 1000U;
        wallpaper_ble_candidate_passkey_t candidate = {0};
        if (snapshot_candidate_passkey(
                transport, &event_value, now_ms, &candidate) &&
            candidate.repeat_pairing_ready) {
            return BLE_GAP_REPEAT_PAIRING_RETRY;
        }
        return BLE_GAP_REPEAT_PAIRING_IGNORE;
    }
    if (callback_incarnation == 0U) {
        release_callback_context(callback_context);
    }
    return 0;
}

static const struct ble_gatt_chr_def k_characteristics[] = {
    {
        .uuid = &k_control_uuid.u,
        .access_cb = wallpaper_ble_gatt_access_callback,
        .arg = (void *)(uintptr_t)1U,
        .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_INDICATE |
                 BLE_GATT_CHR_F_WRITE_ENC |
                 BLE_GATT_CHR_F_WRITE_AUTHEN,
        .val_handle = NULL,
    },
    {
        .uuid = &k_data_uuid.u,
        .access_cb = wallpaper_ble_gatt_access_callback,
        .arg = (void *)(uintptr_t)2U,
        .flags = BLE_GATT_CHR_F_WRITE_NO_RSP |
                 BLE_GATT_CHR_F_WRITE_ENC |
                 BLE_GATT_CHR_F_WRITE_AUTHEN,
        .val_handle = NULL,
    },
    {
        .uuid = &k_status_uuid.u,
        .access_cb = wallpaper_ble_gatt_access_callback,
        .arg = (void *)(uintptr_t)3U,
        .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY |
                 BLE_GATT_CHR_F_READ_ENC |
                 BLE_GATT_CHR_F_READ_AUTHEN,
        .val_handle = NULL,
    },
    {
        .uuid = &k_device_info_uuid.u,
        .access_cb = wallpaper_ble_gatt_access_callback,
        .arg = (void *)(uintptr_t)4U,
        .flags = BLE_GATT_CHR_F_READ |
                 BLE_GATT_CHR_F_READ_ENC |
                 BLE_GATT_CHR_F_READ_AUTHEN,
        .val_handle = NULL,
    },
    {
        .uuid = &k_capabilities_uuid.u,
        .access_cb = wallpaper_ble_gatt_access_callback,
        .arg = (void *)(uintptr_t)5U,
        .flags = BLE_GATT_CHR_F_READ |
                 BLE_GATT_CHR_F_READ_ENC |
                 BLE_GATT_CHR_F_READ_AUTHEN,
        .val_handle = NULL,
    },
    {
        .uuid = &k_storage_info_uuid.u,
        .access_cb = wallpaper_ble_gatt_access_callback,
        .arg = (void *)(uintptr_t)6U,
        .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY |
                 BLE_GATT_CHR_F_READ_ENC |
                 BLE_GATT_CHR_F_READ_AUTHEN,
        .val_handle = NULL,
    },
    {
        .uuid = &k_rebind_uuid.u,
        .access_cb = wallpaper_ble_gatt_access_callback,
        .arg = (void *)(uintptr_t)7U,
        .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_NOTIFY,
        .val_handle = NULL,
    },
    {0},
};

static struct ble_gatt_svc_def k_services[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &k_service_uuid.u,
        .characteristics = k_characteristics,
    },
    {0},
};

static void register_callback(
    struct ble_gatt_register_ctxt *context, void *arg)
{
    wallpaper_ble_transport_t *transport = arg;
    if (context == NULL || transport == NULL ||
        context->op != BLE_GATT_REGISTER_OP_CHR) {
        return;
    }
    if (ble_uuid_cmp(
            context->chr.chr_def->uuid, &k_control_uuid.u) == 0) {
        transport->control_value_handle = context->chr.val_handle;
    } else if (ble_uuid_cmp(
                   context->chr.chr_def->uuid, &k_data_uuid.u) == 0) {
        transport->data_value_handle = context->chr.val_handle;
    } else if (ble_uuid_cmp(
                   context->chr.chr_def->uuid, &k_status_uuid.u) == 0) {
        transport->status_value_handle = context->chr.val_handle;
    } else if (ble_uuid_cmp(
                   context->chr.chr_def->uuid,
                   &k_device_info_uuid.u) == 0) {
        transport->device_info_value_handle = context->chr.val_handle;
    } else if (ble_uuid_cmp(
                   context->chr.chr_def->uuid,
                   &k_capabilities_uuid.u) == 0) {
        transport->capabilities_value_handle = context->chr.val_handle;
    } else if (ble_uuid_cmp(
                   context->chr.chr_def->uuid,
                   &k_storage_info_uuid.u) == 0) {
        transport->storage_info_value_handle = context->chr.val_handle;
    } else if (ble_uuid_cmp(
                   context->chr.chr_def->uuid,
                   &k_rebind_uuid.u) == 0) {
        transport->rebind_value_handle = context->chr.val_handle;
    }
}

static bool start_advertising_now_internal(
    wallpaper_ble_transport_t *transport)
{
    const uint32_t transport_generation = atomic_load_explicit(
        &transport->transport_generation, memory_order_acquire);
    const uint64_t session_epoch = atomic_load_explicit(
        &transport->active_session_epoch, memory_order_acquire);
    if (transport_generation == 0U || session_epoch == 0U) {
        return false;
    }
    static const uint8_t name[] = "EEPaki";
    struct ble_hs_adv_fields fields = {0};
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.name = name;
    fields.name_len = sizeof(name) - 1U;
    fields.name_is_complete = 1U;
    fields.uuids128 = (ble_uuid128_t *)&k_service_uuid;
    fields.num_uuids128 = 1U;
    fields.uuids128_is_complete = 1U;
    if (ble_gap_adv_set_fields(&fields) != 0) {
        return false;
    }
    struct ble_gap_adv_params parameters = {0};
    parameters.conn_mode = BLE_GAP_CONN_MODE_UND;
    parameters.disc_mode = BLE_GAP_DISC_MODE_GEN;
    wallpaper_ble_callback_context_t *advertising_context =
        acquire_callback_context(
            transport, session_epoch, transport_generation, 0U,
            BLE_HS_CONN_HANDLE_NONE);
    if (advertising_context == NULL) {
        return false;
    }
    const int result = ble_gap_adv_start(
        transport->own_address_type, NULL, BLE_HS_FOREVER,
        &parameters, wallpaper_ble_gap_event_callback,
        advertising_context);
    if (result != 0) {
        release_callback_context(advertising_context);
    }
    return result == 0 || result == BLE_HS_EALREADY;
}

static bool attempt_advertising_start(
    void *ctx, uint32_t generation)
{
    wallpaper_ble_transport_t *transport = ctx;
    return transport != NULL && generation != 0U &&
           generation == atomic_load_explicit(
               &transport->transport_generation,
               memory_order_acquire) &&
           atomic_load_explicit(
               &transport->active_session_epoch,
               memory_order_acquire) != 0U &&
           start_advertising_now_internal(transport);
}

static void before_advertising_active_commit(
    void *ctx, uint32_t generation)
{
    /* Test seam: the arbiter owns all readiness and hold state. */
    (void)ctx;
    (void)generation;
}

static void abort_advertising_start(
    void *ctx, uint32_t generation)
{
    (void)generation;
    wallpaper_ble_transport_t *transport = ctx;
    if (transport == NULL) {
        return;
    }
    (void)ble_gap_adv_stop();
}

static wallpaper_ble_advertising_result_t
dispatch_advertising_start(
    wallpaper_ble_transport_t *transport, uint32_t generation)
{
    return wallpaper_ble_transport_readiness_dispatch(
        &transport->advertising_readiness, generation,
        attempt_advertising_start, abort_advertising_start,
        before_advertising_active_commit, transport);
}

static bool disconnect_recovery_lifecycle_is_current(
    const wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *candidate)
{
    return transport != NULL && candidate != NULL &&
           candidate->session_epoch == atomic_load_explicit(
               &transport->active_session_epoch,
               memory_order_acquire) &&
           candidate->transport_generation == atomic_load_explicit(
               &transport->transport_generation,
               memory_order_acquire);
}

static bool suppress_disconnect_recovery_resume(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *candidate)
{
    if (!wallpaper_ble_transport_readiness_cancel(
            &transport->advertising_readiness,
            candidate->transport_generation)) {
        return false;
    }
    transport->disconnect_stop_candidate = *candidate;
    transport->disconnect_stop_intent_valid = true;
    return true;
}

static bool disconnect_recovery_resume_is_suppressed(
    wallpaper_ble_transport_t *transport, uint32_t generation)
{
    bool suppressed = false;
    portENTER_CRITICAL(&transport->disconnect_recovery_lock);
    if (transport->disconnect_stop_intent_valid &&
        transport->disconnect_stop_candidate.transport_generation ==
            generation &&
        transport->last_acknowledged_disconnect_valid &&
        rebind_candidates_equal(
            &transport->disconnect_stop_candidate,
            &transport->last_acknowledged_disconnect)) {
        suppressed = true;
    }
    portEXIT_CRITICAL(&transport->disconnect_recovery_lock);
    if (suppressed) {
        (void)wallpaper_ble_transport_readiness_cancel(
            &transport->advertising_readiness, generation);
    }
    return suppressed;
}

static bool snapshot_disconnect_recovery_candidate(
    wallpaper_ble_transport_t *transport, uint32_t generation,
    wallpaper_rebind_candidate_t *candidate)
{
    bool valid;
    portENTER_CRITICAL(&transport->disconnect_recovery_lock);
    valid = candidate != NULL &&
            wallpaper_ble_disconnect_recovery_is_held(
                &transport->disconnect_recovery) &&
            wallpaper_ble_disconnect_recovery_generation(
                &transport->disconnect_recovery) == generation &&
            transport->disconnect_recovery_candidate.transport_generation ==
                generation;
    if (valid) {
        *candidate = transport->disconnect_recovery_candidate;
    }
    portEXIT_CRITICAL(&transport->disconnect_recovery_lock);
    return valid;
}

static bool attempt_disconnect_recovery_completion(
    void *ctx, uint32_t generation)
{
    wallpaper_ble_transport_t *transport = ctx;
    wallpaper_rebind_candidate_t candidate = {0};
    if (!snapshot_disconnect_recovery_candidate(
            transport, generation, &candidate) ||
        !disconnect_recovery_lifecycle_is_current(
            transport, &candidate)) {
        return false;
    }
    if (!wallpaper_ble_notify_guard_open(
            &transport->notify_guard)) {
        return false;
    }
    if (!disconnect_recovery_lifecycle_is_current(
            transport, &candidate)) {
        wallpaper_ble_notify_guard_close(&transport->notify_guard);
        return false;
    }

    bool completed = false;
    portENTER_CRITICAL(&transport->disconnect_recovery_lock);
    if (disconnect_recovery_lifecycle_is_current(
            transport, &candidate) &&
        rebind_candidates_equal(
            &transport->disconnect_recovery_candidate,
            &candidate) &&
        wallpaper_ble_disconnect_recovery_generation(
            &transport->disconnect_recovery) == generation) {
        transport->last_acknowledged_disconnect = candidate;
        transport->last_acknowledged_disconnect_valid = true;
        memset(&transport->disconnect_recovery_candidate, 0,
               sizeof(transport->disconnect_recovery_candidate));
        completed = true;
    }
    portEXIT_CRITICAL(&transport->disconnect_recovery_lock);
    if (!completed) {
        wallpaper_ble_notify_guard_close(&transport->notify_guard);
    }
    return completed;
}

static void complete_acknowledged_disconnect_recovery(
    wallpaper_ble_transport_t *transport, uint32_t generation)
{
    const bool completed =
        wallpaper_ble_disconnect_recovery_complete(
            &transport->disconnect_recovery, generation,
            attempt_disconnect_recovery_completion, transport);
    if (completed &&
        !wallpaper_ble_transport_readiness_recovery_release(
            &transport->advertising_readiness, generation)) {
        return;
    }
    if (completed && disconnect_recovery_resume_is_suppressed(
                         transport, generation)) {
        return;
    }
    (void)dispatch_advertising_start(transport, generation);
}

static void finish_disconnect_notification_recovery(
    wallpaper_ble_transport_t *transport, uint32_t generation)
{
    if (wallpaper_ble_disconnect_recovery_notification_finished(
            &transport->disconnect_recovery, generation)) {
        complete_acknowledged_disconnect_recovery(
            transport, generation);
    }
}

static void host_sync_callback(void)
{
    wallpaper_ble_transport_t *transport = s_transport;
    if (transport == NULL ||
        ble_hs_id_infer_auto(
            0, &transport->own_address_type) != 0) {
        return;
    }
    const uint32_t generation = atomic_load_explicit(
        &transport->transport_generation, memory_order_acquire);
    (void)wallpaper_ble_transport_readiness_host_sync(
        &transport->advertising_readiness, generation,
        attempt_advertising_start, abort_advertising_start,
        before_advertising_active_commit, transport);
}

static void host_reset_callback(int reason)
{
    ESP_LOGE(k_tag, "NimBLE host reset: %d", reason);
    if (s_transport != NULL) {
        wallpaper_ble_transport_readiness_host_reset(
            &s_transport->advertising_readiness);
    }
}

static void host_task(void *arg)
{
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static void release_deinitialized_transport(
    wallpaper_ble_transport_t *transport)
{
    release_all_callback_contexts_after_host_stop(transport);
    if (transport->event_queue != NULL) {
        vQueueDelete(transport->event_queue);
    }
    if (transport->bond_store_mutex != NULL) {
        vSemaphoreDelete(transport->bond_store_mutex);
        transport->bond_store_mutex = NULL;
    }
    if (s_transport == transport) {
        s_transport = NULL;
    }
    memset(transport, 0, sizeof(*transport));
}

static int stop_nimble_host(void *ctx)
{
    (void)ctx;
    return nimble_port_stop();
}

static int deinit_nimble_host(void *ctx)
{
    (void)ctx;
    return (int)nimble_port_deinit();
}

esp_err_t wallpaper_ble_transport_init(
    wallpaper_ble_transport_t *transport)
{
    if (transport == NULL || s_transport != NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    memset(transport, 0, sizeof(*transport));
    transport->status_lock = (portMUX_TYPE)portMUX_INITIALIZER_UNLOCKED;
    transport->storage_info_lock =
        (portMUX_TYPE)portMUX_INITIALIZER_UNLOCKED;
    transport->authorization_lock =
        (portMUX_TYPE)portMUX_INITIALIZER_UNLOCKED;
    transport->callback_context_lock =
        (portMUX_TYPE)portMUX_INITIALIZER_UNLOCKED;
    transport->candidate_lock =
        (portMUX_TYPE)portMUX_INITIALIZER_UNLOCKED;
    transport->disconnect_recovery_lock =
        (portMUX_TYPE)portMUX_INITIALIZER_UNLOCKED;
    transport->bond_store_mutex = xSemaphoreCreateMutexStatic(
        &transport->bond_store_mutex_storage);
    if (transport->bond_store_mutex == NULL) {
        return ESP_ERR_NO_MEM;
    }
    wallpaper_ble_fence_init(&transport->fence);
    wallpaper_ble_notify_guard_init(&transport->notify_guard);
    wallpaper_ble_disconnect_recovery_init(
        &transport->disconnect_recovery);
    wallpaper_ble_stop_quiescence_init(
        &transport->stop_quiescence);
    wallpaper_ble_disconnect_delivery_init(
        &transport->disconnect_delivery);
    wallpaper_ble_transport_readiness_init(
        &transport->advertising_readiness);
    atomic_init(
        &transport->connection_handle, BLE_HS_CONN_HANDLE_NONE);
    atomic_init(
        &transport->authorized_connection_handle,
        BLE_HS_CONN_HANDLE_NONE);
    atomic_init(&transport->active_session_epoch, 0U);
    atomic_init(&transport->connection_session_epoch, 0U);
    atomic_init(&transport->transport_generation, 0U);
    atomic_init(&transport->connection_generation, 0U);
    if (wallpaper_protocol_encode_capabilities(
            transport->capabilities_value,
            sizeof(transport->capabilities_value)) !=
        WALLPAPER_CAPABILITIES_BYTES) {
        vSemaphoreDelete(transport->bond_store_mutex);
        transport->bond_store_mutex = NULL;
        return ESP_FAIL;
    }
    transport->status_length = WALLPAPER_STATUS_FRAME_BYTES;
    transport->event_queue = xQueueCreate(
        WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH,
        sizeof(wallpaper_ble_event_t));
    if (transport->event_queue == NULL) {
        vSemaphoreDelete(transport->bond_store_mutex);
        transport->bond_store_mutex = NULL;
        return ESP_ERR_NO_MEM;
    }

    esp_err_t error = nimble_port_init();
    if (error != ESP_OK) {
        vQueueDelete(transport->event_queue);
        transport->event_queue = NULL;
        vSemaphoreDelete(transport->bond_store_mutex);
        transport->bond_store_mutex = NULL;
        return error;
    }
    s_transport = transport;
    ble_hs_cfg.reset_cb = host_reset_callback;
    ble_hs_cfg.sync_cb = host_sync_callback;
    ble_hs_cfg.gatts_register_cb = register_callback;
    ble_hs_cfg.gatts_register_arg = transport;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_DISPLAY_ONLY;
    ble_hs_cfg.sm_bonding = 1U;
    ble_hs_cfg.sm_mitm = 1U;
    ble_hs_cfg.sm_sc = 1U;
    ble_hs_cfg.sm_our_key_dist =
        BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist =
        BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    if (ble_att_set_preferred_mtu(
            WALLPAPER_BLE_CALLBACK_MAX_FRAME_BYTES) != 0 ||
        ble_gatts_count_cfg(k_services) != 0 ||
        ble_gatts_add_svcs(k_services) != 0 ||
        ble_svc_gap_device_name_set("EEPaki") != 0) {
        transport->initialized = true;
        transport->host_stopped = true;
        error = nimble_port_deinit();
        if (error != ESP_OK) {
            return error;
        }
        release_deinitialized_transport(transport);
        return ESP_FAIL;
    }
    ble_store_config_init();
    transport->initialized = true;
    nimble_port_freertos_init(host_task);
    return ESP_OK;
}

esp_err_t wallpaper_ble_transport_deinit(
    wallpaper_ble_transport_t *transport)
{
    if (transport == NULL || !transport->initialized) {
        return ESP_OK;
    }
    if (atomic_load_explicit(
            &transport->active_session_epoch,
            memory_order_acquire) != 0U) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!transport->host_stopped &&
        wallpaper_ble_notify_guard_in_flight(
            &transport->notify_guard) != 0U) {
        return ESP_ERR_INVALID_STATE;
    }
    const int deinit_error = wallpaper_ble_host_deinit_attempt(
        &transport->host_stopped, stop_nimble_host,
        deinit_nimble_host, transport);
    if (deinit_error != 0) {
        return (esp_err_t)deinit_error;
    }
    release_deinitialized_transport(transport);
    return ESP_OK;
}

static bool
stop_external_state_is_quiescent(
    wallpaper_ble_transport_t *transport,
    uint32_t generation)
{
    if (transport == NULL || generation == 0U ||
        generation != atomic_load_explicit(
            &transport->transport_generation,
            memory_order_acquire)) {
        return false;
    }
    bool quiescent;
    portENTER_CRITICAL(&transport->disconnect_recovery_lock);
    portENTER_CRITICAL(&transport->candidate_lock);
    quiescent =
        !wallpaper_ble_disconnect_recovery_is_held(
            &transport->disconnect_recovery) &&
        !wallpaper_ble_transport_readiness_recovery_is_held(
            &transport->advertising_readiness, generation) &&
        !transport->live_connection_candidate_valid &&
        !transport->queued_connected_candidate_valid;
    portEXIT_CRITICAL(&transport->candidate_lock);
    portEXIT_CRITICAL(&transport->disconnect_recovery_lock);
    return quiescent;
}

static bool stop_advertising_for_quiescence(void *ctx)
{
    (void)ctx;
    const int result = ble_gap_adv_stop();
    return result == 0 || result == BLE_HS_EALREADY ||
           result == BLE_HS_ENOTCONN;
}

static wallpaper_ble_advertising_result_t
rollback_advertising_open(
    wallpaper_ble_transport_t *transport,
    uint32_t generation, bool guard_open)
{
    const bool stop_requested =
        wallpaper_ble_stop_quiescence_request(
            &transport->stop_quiescence, generation);
    const bool readiness_canceled = stop_requested &&
        wallpaper_ble_transport_readiness_cancel(
            &transport->advertising_readiness, generation);
    const bool advertising_stopped = readiness_canceled &&
        wallpaper_ble_stop_quiescence_ensure_advertising_stopped(
            &transport->stop_quiescence, generation,
            stop_advertising_for_quiescence, transport);
    const bool external_quiescent = advertising_stopped &&
        stop_external_state_is_quiescent(
            transport, generation);
    const bool stop_sealed = external_quiescent &&
        wallpaper_ble_stop_quiescence_try_seal(
            &transport->stop_quiescence, generation,
            external_quiescent);
    const bool notify_sealed = stop_sealed &&
        (guard_open
             ? wallpaper_ble_notify_guard_try_seal_idle(
                   &transport->notify_guard)
             : wallpaper_ble_notify_guard_in_flight(
                   &transport->notify_guard) == 0U);
    const bool closed = notify_sealed &&
        wallpaper_ble_stop_quiescence_finish(
            &transport->stop_quiescence, generation);
    if (!closed) {
        return WALLPAPER_BLE_ADVERTISING_DEFERRED;
    }
    if (guard_open) {
        wallpaper_ble_notify_guard_close(&transport->notify_guard);
    }
    atomic_store_explicit(
        &transport->active_session_epoch, 0U,
        memory_order_release);
    wallpaper_ble_fence_end_session(&transport->fence);
    atomic_store_explicit(
        &transport->transport_generation,
        atomic_load_explicit(
            &transport->fence.transport_generation,
            memory_order_acquire),
        memory_order_release);
    return WALLPAPER_BLE_ADVERTISING_FAILED;
}

wallpaper_ble_advertising_result_t
wallpaper_ble_transport_start_advertising(
    wallpaper_ble_transport_t *transport,
    bool pairing_enabled, uint32_t passkey,
    uint64_t session_epoch)
{
    if (transport == NULL) {
        return WALLPAPER_BLE_ADVERTISING_FAILED;
    }
    const uint64_t active_session_epoch = atomic_load_explicit(
        &transport->active_session_epoch, memory_order_acquire);
    const uint32_t previous_generation = atomic_load_explicit(
        &transport->transport_generation, memory_order_acquire);
    const bool recovery_held = transport->initialized &&
        wallpaper_ble_transport_readiness_recovery_is_held(
            &transport->advertising_readiness, previous_generation);
    const wallpaper_ble_start_preflight_t preflight =
        wallpaper_ble_transport_start_preflight(
            transport->initialized, active_session_epoch,
            recovery_held, session_epoch, pairing_enabled, passkey);
    if (preflight == WALLPAPER_BLE_START_PREFLIGHT_RETAINED) {
        return WALLPAPER_BLE_ADVERTISING_DEFERRED;
    }
    if (preflight == WALLPAPER_BLE_START_PREFLIGHT_REJECTED) {
        return WALLPAPER_BLE_ADVERTISING_FAILED;
    }
    clear_stop_tracking_for_generation(
        transport, previous_generation);
    clear_pending_disconnect_event(transport, previous_generation);
    atomic_store_explicit(
        &transport->active_session_epoch, 0U,
        memory_order_release);
    clear_stop_tracking_for_generation(
        transport, previous_generation);
    clear_authorization(transport);
    clear_rebind_subscription(transport);
    wallpaper_ble_transport_clear_candidate_passkey(transport);
    atomic_store_explicit(
        &transport->connection_generation, 0U,
        memory_order_release);
    atomic_store_explicit(
        &transport->connection_session_epoch, 0U,
        memory_order_release);
    const uint32_t transport_generation =
        wallpaper_ble_fence_begin_session(
            &transport->fence, session_epoch);
    atomic_store_explicit(
        &transport->transport_generation,
        transport_generation, memory_order_release);
    clear_authentication_failure_latch(transport);
    if (!wallpaper_ble_stop_quiescence_begin(
            &transport->stop_quiescence,
            transport_generation)) {
        return rollback_advertising_open(
            transport, transport_generation, false);
    }
    (void)xQueueReset(transport->event_queue);
    portENTER_CRITICAL(&transport->status_lock);
    transport->status_length = WALLPAPER_STATUS_FRAME_BYTES;
    portEXIT_CRITICAL(&transport->status_lock);
    atomic_store_explicit(
        &transport->active_session_epoch,
        session_epoch, memory_order_release);
    if (!wallpaper_ble_notify_guard_open(
            &transport->notify_guard)) {
        return rollback_advertising_open(
            transport, transport_generation, false);
    }
    const wallpaper_ble_advertising_result_t result =
        wallpaper_ble_transport_readiness_open(
            &transport->advertising_readiness,
            transport_generation,
            attempt_advertising_start, abort_advertising_start,
            before_advertising_active_commit, transport);
    return result == WALLPAPER_BLE_ADVERTISING_FAILED
        ? rollback_advertising_open(
              transport, transport_generation, true)
        : result;
}

wallpaper_ble_advertising_result_t
wallpaper_ble_transport_advertising_status(
    const wallpaper_ble_transport_t *transport)
{
    if (transport == NULL || !transport->initialized) {
        return WALLPAPER_BLE_ADVERTISING_FAILED;
    }
    const uint32_t generation = atomic_load_explicit(
        &transport->transport_generation, memory_order_acquire);
    return wallpaper_ble_transport_readiness_status(
        &transport->advertising_readiness, generation);
}

bool wallpaper_ble_transport_begin_stop(
    wallpaper_ble_transport_t *transport,
    uint64_t expected_session_epoch)
{
    if (transport == NULL || !transport->initialized ||
        expected_session_epoch == 0U ||
        expected_session_epoch != atomic_load_explicit(
            &transport->active_session_epoch,
            memory_order_acquire)) {
        return false;
    }
    const uint32_t generation = atomic_load_explicit(
        &transport->transport_generation, memory_order_acquire);
    if (!wallpaper_ble_stop_quiescence_request(
            &transport->stop_quiescence, generation)) {
        return false;
    }
    if (!wallpaper_ble_transport_readiness_cancel(
            &transport->advertising_readiness, generation)) {
        return false;
    }
    return wallpaper_ble_stop_quiescence_ensure_advertising_stopped(
        &transport->stop_quiescence, generation,
        stop_advertising_for_quiescence, transport);
}

bool wallpaper_ble_transport_stop_advertising(
    wallpaper_ble_transport_t *transport)
{
    if (transport == NULL || !transport->initialized) {
        return false;
    }
    const uint32_t stopped_generation = atomic_load_explicit(
        &transport->transport_generation, memory_order_acquire);
    if (!wallpaper_ble_stop_quiescence_finish(
            &transport->stop_quiescence, stopped_generation)) {
        return false;
    }
    clear_stop_tracking_for_generation(
        transport, stopped_generation);
    clear_pending_disconnect_event(transport, stopped_generation);
    (void)wallpaper_ble_transport_readiness_cancel(
        &transport->advertising_readiness, stopped_generation);
    wallpaper_ble_notify_guard_close(&transport->notify_guard);
    atomic_store_explicit(
        &transport->active_session_epoch, 0U,
        memory_order_release);
    clear_stop_tracking_for_generation(
        transport, stopped_generation);
    wallpaper_ble_fence_end_session(&transport->fence);
    atomic_store_explicit(
        &transport->transport_generation,
        atomic_load_explicit(
            &transport->fence.transport_generation,
            memory_order_acquire),
        memory_order_release);
    atomic_store_explicit(
        &transport->connection_generation, 0U,
        memory_order_release);
    atomic_store_explicit(
        &transport->connection_session_epoch, 0U,
        memory_order_release);
    clear_authorization(transport);
    clear_authentication_failure_latch(transport);
    clear_rebind_subscription(transport);
    wallpaper_ble_transport_clear_candidate_passkey(transport);
    (void)xQueueReset(transport->event_queue);
    return true;
}

void wallpaper_ble_transport_disconnect(
    wallpaper_ble_transport_t *transport)
{
    if (transport == NULL || !transport->initialized) {
        return;
    }
    const uint16_t connection_handle =
        invalidate_connection_candidate(transport);
    wallpaper_ble_stamp_t connection_stamp = {0};
    const bool has_connection_stamp =
        connection_handle != BLE_HS_CONN_HANDLE_NONE &&
        snapshot_connection_callback_context(
            transport, connection_handle, &connection_stamp);
    atomic_store_explicit(
        &transport->authorized_connection_handle,
        BLE_HS_CONN_HANDLE_NONE, memory_order_release);
    if (connection_handle != BLE_HS_CONN_HANDLE_NONE) {
        const int result = ble_gap_terminate(
            connection_handle, BLE_ERR_REM_USER_CONN_TERM);
        if (result == BLE_HS_ENOTCONN && has_connection_stamp) {
            (void)wallpaper_ble_fence_disconnect(
                &transport->fence, connection_stamp);
            release_connection_callback_context(
                transport, connection_stamp);
        }
        if (result != 0 && result != BLE_HS_ENOTCONN) {
            ESP_LOGW(k_tag, "disconnect failed: %d", result);
        }
    }
}

bool wallpaper_ble_transport_take_event(
    wallpaper_ble_transport_t *transport,
    uint64_t expected_session_epoch,
    wallpaper_ble_event_t *event)
{
    if (transport == NULL || event == NULL ||
        transport->event_queue == NULL ||
        expected_session_epoch == 0U) {
        return false;
    }
    const uint32_t generation =
        wallpaper_ble_transport_generation(transport);
    if (take_authentication_failure_latch(
            transport, expected_session_epoch, generation, event)) {
        return true;
    }
    while (xQueueReceive(
               transport->event_queue, event, 0) == pdTRUE) {
        if (event->type == WALLPAPER_BLE_EVENT_CONNECTED) {
            clear_queued_connected_candidate(transport, event);
        }
        if (event->session_epoch == expected_session_epoch &&
            event->transport_generation == generation) {
            if (event->type == WALLPAPER_BLE_EVENT_DISCONNECTED &&
                !consume_queued_disconnect_event(
                    transport, event)) {
                continue;
            }
            return true;
        }
    }
    if (take_pending_disconnect_event(
            transport, expected_session_epoch, generation, event)) {
        return true;
    }
    if (wallpaper_ble_fence_take_overflow(
            &transport->fence, generation)) {
        memset(event, 0, sizeof(*event));
        event->type = WALLPAPER_BLE_EVENT_BUSY;
        event->connection_handle = atomic_load_explicit(
            &transport->connection_handle, memory_order_acquire);
        event->session_epoch = expected_session_epoch;
        event->transport_generation = generation;
        wallpaper_ble_stamp_t stamp;
        if (wallpaper_ble_fence_stamp_current(
                &transport->fence, generation,
                event->connection_handle, &stamp)) {
            event->connection_incarnation =
                stamp.connection_incarnation;
        }
        return true;
    }
    return false;
}

uint32_t wallpaper_ble_transport_generation(
    const wallpaper_ble_transport_t *transport)
{
    return transport == NULL
               ? 0U
               : atomic_load_explicit(
                     &transport->fence.transport_generation,
                     memory_order_acquire);
}

void wallpaper_ble_transport_authorize_connection(
    wallpaper_ble_transport_t *transport,
    uint16_t connection_handle, uint64_t connection_incarnation,
    wallpaper_owner_identity_t peer, bool authorized)
{
    if (transport == NULL) {
        return;
    }
    const wallpaper_ble_stamp_t stamp = {
        .session_epoch = atomic_load_explicit(
            &transport->fence.active_session_epoch,
            memory_order_acquire),
        .connection_incarnation = connection_incarnation,
        .transport_generation = wallpaper_ble_transport_generation(
            transport),
        .connection_handle = connection_handle,
    };
    const bool accepted =
        authorized &&
        wallpaper_ble_fence_authorize(
            &transport->fence, stamp);
    if (!accepted) {
        clear_authorization(transport);
        return;
    }
    portENTER_CRITICAL(&transport->authorization_lock);
    transport->authorized_stamp = stamp;
    transport->authorized_peer = peer;
    transport->authorized_peer_valid = true;
    portEXIT_CRITICAL(&transport->authorization_lock);
    atomic_store_explicit(
        &transport->authorized_connection_handle,
        connection_handle, memory_order_release);
}

bool wallpaper_ble_transport_event_is_current(
    const wallpaper_ble_transport_t *transport,
    const wallpaper_ble_event_t *event)
{
    if (transport == NULL || event == NULL) {
        return false;
    }
    const wallpaper_ble_stamp_t stamp = {
        .session_epoch = event->session_epoch,
        .connection_incarnation = event->connection_incarnation,
        .transport_generation = event->transport_generation,
        .connection_handle = event->connection_handle,
    };
    if (wallpaper_ble_fence_is_current(&transport->fence, stamp)) {
        return true;
    }
    if (event->type != WALLPAPER_BLE_EVENT_DISCONNECTED) {
        return false;
    }

    const wallpaper_rebind_candidate_t candidate =
        candidate_from_event(event);
    wallpaper_ble_transport_t *mutable_transport =
        (wallpaper_ble_transport_t *)transport;
    bool current = false;
    portENTER_CRITICAL(&mutable_transport->disconnect_recovery_lock);
    current = wallpaper_ble_disconnect_recovery_is_held(
                  &transport->disconnect_recovery) &&
        wallpaper_ble_disconnect_recovery_generation(
            &transport->disconnect_recovery) ==
            candidate.transport_generation &&
        rebind_candidates_equal(
            &transport->disconnect_recovery_candidate, &candidate) &&
        !(transport->last_acknowledged_disconnect_valid &&
          rebind_candidates_equal(
              &transport->last_acknowledged_disconnect, &candidate));
    portEXIT_CRITICAL(&mutable_transport->disconnect_recovery_lock);
    return current;
}

static bool nonce_is_nonzero(
    const uint8_t nonce[WALLPAPER_REBIND_NONCE_BYTES])
{
    uint8_t combined = 0U;
    for (size_t index = 0U;
         index < WALLPAPER_REBIND_NONCE_BYTES; ++index) {
        combined |= nonce[index];
    }
    return combined != 0U;
}

bool wallpaper_ble_transport_set_candidate_passkey(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *candidate,
    const uint8_t nonce[WALLPAPER_REBIND_NONCE_BYTES],
    uint32_t passkey, uint64_t deadline_ms)
{
    const int64_t now_us = esp_timer_get_time();
    if (transport == NULL || !transport->initialized ||
        candidate == NULL || nonce == NULL || passkey > 999999U ||
        deadline_ms == 0U || now_us < 0 ||
        deadline_ms <= (uint64_t)now_us / 1000U ||
        !nonce_is_nonzero(nonce)) {
        return false;
    }
    struct ble_gap_conn_desc descriptor;
    wallpaper_owner_identity_t descriptor_peer = {0};
    wallpaper_owner_security_t security = {0};
    if (ble_gap_conn_find(
            candidate->connection_handle, &descriptor) != 0 ||
        !peer_from_descriptor(
            &descriptor, &descriptor_peer, &security)) {
        return false;
    }
    bool armed = false;
    portENTER_CRITICAL(&transport->candidate_lock);
    armed = candidate_matches_current_fence(
        transport, candidate, descriptor_peer);
    if (armed) {
        memset(
            &transport->candidate_passkey, 0,
            sizeof(transport->candidate_passkey));
        transport->candidate_passkey.candidate = *candidate;
        memcpy(
            transport->candidate_passkey.nonce, nonce,
            WALLPAPER_REBIND_NONCE_BYTES);
        transport->candidate_passkey.passkey = passkey;
        transport->candidate_passkey.deadline_ms = deadline_ms;
        transport->candidate_passkey.repeat_pairing_ready = false;
        transport->candidate_passkey.armed = true;
    }
    portEXIT_CRITICAL(&transport->candidate_lock);
    return armed;
}

bool wallpaper_ble_transport_migrate_candidate_identity(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *current_candidate,
    const wallpaper_rebind_candidate_t *resolved_candidate)
{
    const int64_t now_us = esp_timer_get_time();
    if (transport == NULL || !transport->initialized ||
        current_candidate == NULL || resolved_candidate == NULL ||
        now_us < 0 ||
        !rebind_candidate_stamps_equal(
            current_candidate, resolved_candidate) ||
        !candidate_matches_current_connection(
            transport, resolved_candidate)) {
        return false;
    }

    const uint64_t now_ms = (uint64_t)now_us / 1000U;
    bool migrated = false;
    portENTER_CRITICAL(&transport->disconnect_recovery_lock);
    portENTER_CRITICAL(&transport->candidate_lock);
    if (transport->candidate_passkey.armed &&
        transport->candidate_passkey.deadline_ms != 0U &&
        now_ms < transport->candidate_passkey.deadline_ms &&
        rebind_candidates_equal(
            &transport->candidate_passkey.candidate,
            current_candidate)) {
        transport->candidate_passkey.candidate = *resolved_candidate;
        if (transport->live_connection_candidate_valid &&
            rebind_candidates_equal(
                &transport->live_connection_candidate,
                current_candidate)) {
            transport->live_connection_candidate = *resolved_candidate;
        }
        if (transport->queued_connected_candidate_valid &&
            rebind_candidates_equal(
                &transport->queued_connected_candidate,
                current_candidate)) {
            transport->queued_connected_candidate = *resolved_candidate;
        }
        migrated = true;
    }
    portEXIT_CRITICAL(&transport->candidate_lock);
    portEXIT_CRITICAL(&transport->disconnect_recovery_lock);
    return migrated;
}

bool wallpaper_ble_transport_mark_repeat_pairing_ready(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *candidate)
{
    const int64_t now_us = esp_timer_get_time();
    if (transport == NULL || !transport->initialized ||
        candidate == NULL || now_us < 0 ||
        !candidate_matches_current_connection(transport, candidate)) {
        return false;
    }

    const uint64_t now_ms = (uint64_t)now_us / 1000U;
    bool marked = false;
    portENTER_CRITICAL(&transport->candidate_lock);
    if (transport->candidate_passkey.armed &&
        transport->candidate_passkey.deadline_ms != 0U &&
        now_ms < transport->candidate_passkey.deadline_ms &&
        rebind_candidates_equal(
            &transport->candidate_passkey.candidate, candidate)) {
        /*
         * Task 6 calls this only after Task 4 has durably journaled and
         * verified the same-identity snapshot and deleted the old bond.
         */
        transport->candidate_passkey.repeat_pairing_ready = true;
        marked = true;
    }
    portEXIT_CRITICAL(&transport->candidate_lock);
    return marked;
}

bool wallpaper_ble_transport_initiate_security(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *candidate)
{
    if (transport == NULL || !transport->initialized ||
        candidate == NULL ||
        !candidate_matches_current_connection(transport, candidate)) {
        return false;
    }
    const wallpaper_ble_event_t owner_event = {
        .connection_handle = candidate->connection_handle,
        .session_epoch = candidate->session_epoch,
        .connection_incarnation =
            candidate->connection_incarnation,
        .transport_generation = candidate->transport_generation,
        .peer = candidate->peer,
    };
    if (!connection_is_authorized(transport, &owner_event)) {
        return false;
    }
    /*
     * The worker reaches this point only after matching CONNECTED.peer to the
     * durable Owner and authorizing this exact stamp. GATT data remains
     * inaccessible until its independent encryption/authentication gates pass.
     */
    const int result = ble_gap_security_initiate(
        candidate->connection_handle);
    return result == 0 || result == BLE_HS_EALREADY;
}

void wallpaper_ble_transport_clear_candidate_passkey(
    wallpaper_ble_transport_t *transport)
{
    if (transport == NULL) {
        return;
    }
    portENTER_CRITICAL(&transport->candidate_lock);
    memset(
        &transport->candidate_passkey, 0,
        sizeof(transport->candidate_passkey));
    portEXIT_CRITICAL(&transport->candidate_lock);
}

bool wallpaper_ble_transport_publish_rebind_status(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *expected_candidate,
    const uint8_t bytes[WALLPAPER_REBIND_STATUS_BYTES])
{
    if (transport == NULL || !transport->initialized ||
        expected_candidate == NULL || bytes == NULL ||
        transport->rebind_value_handle == 0U ||
        !wallpaper_ble_notify_guard_acquire(
            &transport->notify_guard)) {
        return false;
    }

    bool notified = false;
    wallpaper_ble_stamp_t stamp = {0};
    struct ble_gap_conn_desc descriptor;
    wallpaper_owner_identity_t peer = {0};
    wallpaper_owner_security_t security = {0};
    wallpaper_rebind_candidate_t current_candidate = {0};
    if (candidate_matches_current_connection(
            transport, expected_candidate) &&
        snapshot_rebind_notification(transport, &stamp) &&
        wallpaper_ble_fence_is_current(&transport->fence, stamp) &&
        ble_gap_conn_find(stamp.connection_handle, &descriptor) == 0 &&
        peer_from_descriptor(&descriptor, &peer, &security)) {
        current_candidate = (wallpaper_rebind_candidate_t){
            .session_epoch = stamp.session_epoch,
            .connection_incarnation = stamp.connection_incarnation,
            .transport_generation = stamp.transport_generation,
            .connection_handle = stamp.connection_handle,
            .peer = peer,
        };
    }
    if (rebind_candidates_equal(
            expected_candidate, &current_candidate)) {
        struct os_mbuf *packet = ble_hs_mbuf_from_flat(
            bytes, WALLPAPER_REBIND_STATUS_BYTES);
        notified = packet != NULL &&
            ble_gatts_notify_custom(
                stamp.connection_handle,
                transport->rebind_value_handle, packet) == 0;
    }

    if (wallpaper_ble_notify_guard_release(
            &transport->notify_guard)) {
        finish_disconnect_notification_recovery(
            transport,
            wallpaper_ble_disconnect_recovery_generation(
                &transport->disconnect_recovery));
    }
    return notified;
}

bool wallpaper_ble_transport_revoke_authorized_event(
    wallpaper_ble_transport_t *transport,
    const wallpaper_ble_event_t *event)
{
    if (transport == NULL || event == NULL ||
        event->type !=
            WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED) {
        return false;
    }
    const wallpaper_ble_stamp_t stamp = {
        .session_epoch = event->session_epoch,
        .connection_incarnation = event->connection_incarnation,
        .transport_generation = event->transport_generation,
        .connection_handle = event->connection_handle,
    };
    bool matches;
    portENTER_CRITICAL(&transport->authorization_lock);
    matches = transport->authorized_peer_valid &&
              transport->authorized_stamp.session_epoch ==
                  stamp.session_epoch &&
              transport->authorized_stamp.connection_incarnation ==
                  stamp.connection_incarnation &&
              transport->authorized_stamp.transport_generation ==
                  stamp.transport_generation &&
              transport->authorized_stamp.connection_handle ==
                  stamp.connection_handle &&
              peer_identity_equal(
                  transport->authorized_peer, event->peer);
    if (matches) {
        memset(
            &transport->authorized_stamp, 0,
            sizeof(transport->authorized_stamp));
        memset(
            &transport->authorized_peer, 0,
            sizeof(transport->authorized_peer));
        transport->authorized_peer_valid = false;
        transport->status_notify_subscribed = false;
        transport->storage_info_notify_subscribed = false;
    }
    portEXIT_CRITICAL(&transport->authorization_lock);
    if (!matches) {
        return false;
    }
    atomic_store_explicit(
        &transport->authorized_connection_handle,
        BLE_HS_CONN_HANDLE_NONE, memory_order_release);
    const int result = ble_gap_terminate(
        stamp.connection_handle, BLE_ERR_REM_USER_CONN_TERM);
    if (result == BLE_HS_ENOTCONN) {
        (void)wallpaper_ble_fence_disconnect(
            &transport->fence, stamp);
        release_connection_callback_context(transport, stamp);
        finish_disconnect_notification_recovery(
            transport,
            wallpaper_ble_disconnect_recovery_generation(
                &transport->disconnect_recovery));
    } else if (result != 0) {
        ESP_LOGW(k_tag, "auth-loss disconnect failed: %d", result);
    }
    return true;
}

bool wallpaper_ble_transport_publish_status(
    wallpaper_ble_transport_t *transport,
    const uint8_t *bytes, size_t length)
{
    if (transport == NULL || bytes == NULL ||
        length != WALLPAPER_STATUS_FRAME_BYTES) {
        return false;
    }
    portENTER_CRITICAL(&transport->status_lock);
    memcpy(transport->status_value, bytes, length);
    transport->status_length = (uint16_t)length;
    portEXIT_CRITICAL(&transport->status_lock);

    if (!wallpaper_ble_notify_guard_acquire(
            &transport->notify_guard)) {
        return false;
    }

    bool notified = false;
    wallpaper_ble_stamp_t authorized_stamp = {0};
    wallpaper_owner_identity_t authorized_peer = {0};
    struct ble_gap_conn_desc descriptor;
    wallpaper_owner_identity_t current_peer = {0};
    wallpaper_owner_security_t security = {0};
    if (transport->status_value_handle != 0U &&
        snapshot_authorized_notification(
            transport, &authorized_stamp, &authorized_peer, false) &&
        wallpaper_ble_fence_is_authorized(
            &transport->fence, authorized_stamp) &&
        ble_gap_conn_find(
            authorized_stamp.connection_handle, &descriptor) == 0 &&
        peer_from_descriptor(
            &descriptor, &current_peer, &security) &&
        security.encrypted &&
        security.authenticated &&
        security.bonded &&
        security.secure_connections &&
        peer_identity_equal(authorized_peer, current_peer)) {
        struct os_mbuf *packet = ble_hs_mbuf_from_flat(
            bytes, (uint16_t)length);
        notified =
            packet != NULL &&
            ble_gatts_notify_custom(
                authorized_stamp.connection_handle,
                transport->status_value_handle, packet) == 0;
    }

    if (wallpaper_ble_notify_guard_release(
            &transport->notify_guard)) {
        finish_disconnect_notification_recovery(
            transport,
            wallpaper_ble_disconnect_recovery_generation(
                &transport->disconnect_recovery));
    }
    return notified;
}

bool wallpaper_ble_transport_publish_storage_info(
    wallpaper_ble_transport_t *transport,
    const uint8_t *bytes, size_t length)
{
    if (transport == NULL || bytes == NULL ||
        length != WALLPAPER_STORAGE_INFO_BYTES) {
        return false;
    }
    portENTER_CRITICAL(&transport->storage_info_lock);
    memcpy(transport->storage_info_value, bytes, length);
    transport->storage_info_valid = true;
    portEXIT_CRITICAL(&transport->storage_info_lock);

    if (!wallpaper_ble_notify_guard_acquire(
            &transport->notify_guard)) {
        return true;
    }
    wallpaper_ble_stamp_t authorized_stamp = {0};
    wallpaper_owner_identity_t authorized_peer = {0};
    struct ble_gap_conn_desc descriptor;
    wallpaper_owner_identity_t current_peer = {0};
    wallpaper_owner_security_t security = {0};
    if (transport->storage_info_value_handle != 0U &&
        snapshot_authorized_notification(
            transport, &authorized_stamp, &authorized_peer, true) &&
        wallpaper_ble_fence_is_authorized(
            &transport->fence, authorized_stamp) &&
        ble_gap_conn_find(
            authorized_stamp.connection_handle, &descriptor) == 0 &&
        peer_from_descriptor(
            &descriptor, &current_peer, &security) &&
        security.encrypted && security.authenticated && security.bonded &&
        security.secure_connections &&
        peer_identity_equal(authorized_peer, current_peer)) {
        struct os_mbuf *packet = ble_hs_mbuf_from_flat(
            bytes, (uint16_t)length);
        if (packet != NULL) {
            (void)ble_gatts_notify_custom(
                authorized_stamp.connection_handle,
                transport->storage_info_value_handle, packet);
        }
    }
    if (wallpaper_ble_notify_guard_release(
            &transport->notify_guard)) {
        finish_disconnect_notification_recovery(
            transport,
            wallpaper_ble_disconnect_recovery_generation(
                &transport->disconnect_recovery));
    }
    return true;
}

static bool bond_store_lock(wallpaper_ble_transport_t *transport)
{
    return transport != NULL && transport->bond_store_mutex != NULL &&
           xSemaphoreTake(
               transport->bond_store_mutex, portMAX_DELAY) == pdTRUE;
}

static void bond_store_unlock(wallpaper_ble_transport_t *transport)
{
    if (transport != NULL && transport->bond_store_mutex != NULL) {
        (void)xSemaphoreGive(transport->bond_store_mutex);
    }
}

bool wallpaper_ble_transport_disconnect_candidate(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *expected_candidate)
{
    if (transport == NULL || !transport->initialized ||
        expected_candidate == NULL) {
        return false;
    }
    struct ble_gap_conn_desc descriptor;
    wallpaper_owner_identity_t descriptor_peer = {0};
    wallpaper_owner_security_t security = {0};
    if (ble_gap_conn_find(
            expected_candidate->connection_handle, &descriptor) != 0 ||
        !peer_from_descriptor(
            &descriptor, &descriptor_peer, &security) ||
        !invalidate_expected_connection_candidate(
            transport, expected_candidate, descriptor_peer)) {
        return false;
    }
    clear_authorization(transport);
    const int result = ble_gap_terminate(
        expected_candidate->connection_handle,
        BLE_ERR_REM_USER_CONN_TERM);
    if (result == BLE_HS_ENOTCONN) {
        const wallpaper_ble_event_t disconnected = {
            .type = WALLPAPER_BLE_EVENT_DISCONNECTED,
            .connection_handle = expected_candidate->connection_handle,
            .session_epoch = expected_candidate->session_epoch,
            .connection_incarnation =
                expected_candidate->connection_incarnation,
            .transport_generation =
                expected_candidate->transport_generation,
            .peer = expected_candidate->peer,
        };
        const wallpaper_ble_stamp_t stamp = {
            .session_epoch = expected_candidate->session_epoch,
            .connection_incarnation =
                expected_candidate->connection_incarnation,
            .transport_generation =
                expected_candidate->transport_generation,
            .connection_handle =
                expected_candidate->connection_handle,
        };
        (void)wallpaper_ble_fence_disconnect(
            &transport->fence, stamp);
        clear_live_connection_candidate(transport, &disconnected);
        release_connection_callback_context(transport, stamp);
        return true;
    }
    if (result == 0) {
        return true;
    }
    const wallpaper_ble_stamp_t stamp = {
        .session_epoch = expected_candidate->session_epoch,
        .connection_incarnation =
            expected_candidate->connection_incarnation,
        .transport_generation =
            expected_candidate->transport_generation,
        .connection_handle = expected_candidate->connection_handle,
    };
    portENTER_CRITICAL(&transport->candidate_lock);
    if (wallpaper_ble_fence_is_current(&transport->fence, stamp) &&
        atomic_load_explicit(
            &transport->connection_handle,
            memory_order_acquire) == BLE_HS_CONN_HANDLE_NONE) {
        atomic_store_explicit(
            &transport->connection_handle,
            expected_candidate->connection_handle,
            memory_order_release);
    }
    portEXIT_CRITICAL(&transport->candidate_lock);
    return false;
}

static bool acknowledge_disconnect_recovery(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *expected_candidate,
    bool for_stop)
{
    if (transport == NULL || !transport->initialized ||
        expected_candidate == NULL) {
        return false;
    }
    bool accepted = false;
    bool completion_requested = false;
    portENTER_CRITICAL(&transport->disconnect_recovery_lock);
    if (wallpaper_ble_disconnect_recovery_is_held(
            &transport->disconnect_recovery) &&
        wallpaper_ble_disconnect_recovery_generation(
            &transport->disconnect_recovery) ==
            expected_candidate->transport_generation &&
        rebind_candidates_equal(
            &transport->disconnect_recovery_candidate,
            expected_candidate) &&
        disconnect_recovery_lifecycle_is_current(
            transport, expected_candidate)) {
        const bool stop_intent_ready = !for_stop ||
            suppress_disconnect_recovery_resume(
                transport, expected_candidate);
        accepted = stop_intent_ready &&
            wallpaper_ble_disconnect_recovery_acknowledge(
                &transport->disconnect_recovery,
                expected_candidate->transport_generation);
        if (accepted) {
            transport->last_acknowledged_disconnect =
                *expected_candidate;
            transport->last_acknowledged_disconnect_valid = true;
            clear_pending_disconnect_event_locked(
                transport,
                expected_candidate->transport_generation);
        }
        completion_requested = accepted;
    } else if (transport->last_acknowledged_disconnect_valid &&
               rebind_candidates_equal(
                   &transport->last_acknowledged_disconnect,
                   expected_candidate) &&
               (!for_stop ||
                ((!wallpaper_ble_disconnect_recovery_is_held(
                      &transport->disconnect_recovery) ||
                  (wallpaper_ble_disconnect_recovery_generation(
                       &transport->disconnect_recovery) ==
                       expected_candidate->transport_generation &&
                   rebind_candidates_equal(
                       &transport->disconnect_recovery_candidate,
                       expected_candidate))) &&
                 transport->disconnect_stop_intent_valid &&
                 rebind_candidates_equal(
                     &transport->disconnect_stop_candidate,
                     expected_candidate)))) {
        accepted = true;
        clear_pending_disconnect_event_locked(
            transport,
            expected_candidate->transport_generation);
    }
    portEXIT_CRITICAL(&transport->disconnect_recovery_lock);
    if (completion_requested) {
        complete_acknowledged_disconnect_recovery(
            transport, expected_candidate->transport_generation);
    }
    return accepted;
}

bool wallpaper_ble_transport_acknowledge_disconnect_recovery(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *expected_candidate)
{
    return acknowledge_disconnect_recovery(
        transport, expected_candidate, false);
}

bool wallpaper_ble_transport_acknowledge_disconnect_for_stop(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *expected_candidate)
{
    return acknowledge_disconnect_recovery(
        transport, expected_candidate, true);
}

bool wallpaper_ble_transport_disconnect_recovery_released(
    const wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *expected_candidate)
{
    if (transport == NULL || !transport->initialized ||
        expected_candidate == NULL ||
        expected_candidate->session_epoch != atomic_load_explicit(
            &transport->active_session_epoch,
            memory_order_acquire) ||
        expected_candidate->transport_generation !=
            atomic_load_explicit(
                &transport->transport_generation,
                memory_order_acquire)) {
        return false;
    }
    wallpaper_ble_transport_t *mutable_transport =
        (wallpaper_ble_transport_t *)transport;
    if (!wallpaper_ble_notify_guard_acquire(
            &mutable_transport->notify_guard)) {
        return false;
    }
    bool released;
    portENTER_CRITICAL(&mutable_transport->disconnect_recovery_lock);
    released = transport->last_acknowledged_disconnect_valid &&
        rebind_candidates_equal(
            &transport->last_acknowledged_disconnect,
            expected_candidate) &&
        !wallpaper_ble_disconnect_recovery_is_held(
            &transport->disconnect_recovery) &&
        !wallpaper_ble_transport_readiness_recovery_is_held(
            &transport->advertising_readiness,
            expected_candidate->transport_generation);
    portEXIT_CRITICAL(&mutable_transport->disconnect_recovery_lock);
    (void)wallpaper_ble_notify_guard_release(
        &mutable_transport->notify_guard);
    return released;
}

static bool stop_replacement_candidate_is_valid(
    const wallpaper_rebind_candidate_t *candidate,
    uint64_t session_epoch, uint32_t transport_generation,
    const wallpaper_rebind_candidate_t *stopped_candidate)
{
    return candidate->session_epoch == session_epoch &&
           candidate->transport_generation == transport_generation &&
           candidate->connection_incarnation != 0U &&
           candidate->connection_handle != BLE_HS_CONN_HANDLE_NONE &&
           candidate->peer.length == 7U &&
           (stopped_candidate == NULL ||
            !rebind_candidates_equal(candidate, stopped_candidate));
}

wallpaper_ble_disconnect_stop_status_t
wallpaper_ble_transport_disconnect_stop_status(
    const wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_candidate_t *expected_candidate,
    wallpaper_rebind_candidate_t *replacement_candidate)
{
    if (transport == NULL || !transport->initialized ||
        replacement_candidate == NULL) {
        return WALLPAPER_BLE_DISCONNECT_STOP_BLOCKED;
    }
    const uint64_t session_epoch = atomic_load_explicit(
        &transport->active_session_epoch, memory_order_acquire);
    const uint32_t transport_generation = atomic_load_explicit(
        &transport->transport_generation, memory_order_acquire);
    if (session_epoch == 0U || transport_generation == 0U ||
        (expected_candidate != NULL &&
         (expected_candidate->session_epoch != session_epoch ||
          expected_candidate->transport_generation !=
              transport_generation))) {
        return WALLPAPER_BLE_DISCONNECT_STOP_BLOCKED;
    }
    wallpaper_ble_transport_t *mutable_transport =
        (wallpaper_ble_transport_t *)transport;
    wallpaper_ble_disconnect_stop_status_t status =
        WALLPAPER_BLE_DISCONNECT_STOP_BLOCKED;
    memset(replacement_candidate, 0, sizeof(*replacement_candidate));
    portENTER_CRITICAL(&mutable_transport->disconnect_recovery_lock);
    const bool exact_stop_recovery_complete =
        expected_candidate == NULL ||
        (transport->disconnect_stop_intent_valid &&
         rebind_candidates_equal(
             &transport->disconnect_stop_candidate,
             expected_candidate) &&
         transport->last_acknowledged_disconnect_valid &&
         rebind_candidates_equal(
             &transport->last_acknowledged_disconnect,
             expected_candidate));
    if (exact_stop_recovery_complete &&
        !wallpaper_ble_disconnect_recovery_is_held(
            &transport->disconnect_recovery) &&
        !wallpaper_ble_transport_readiness_recovery_is_held(
            &transport->advertising_readiness,
            transport_generation)) {
        portENTER_CRITICAL(&mutable_transport->candidate_lock);
        const wallpaper_rebind_candidate_t *replacement = NULL;
        if (transport->live_connection_candidate_valid) {
            replacement = &transport->live_connection_candidate;
        } else if (transport->queued_connected_candidate_valid) {
            replacement = &transport->queued_connected_candidate;
        }
        if (replacement != NULL) {
            if (stop_replacement_candidate_is_valid(
                    replacement, session_epoch,
                    transport_generation, expected_candidate)) {
                *replacement_candidate = *replacement;
                status = WALLPAPER_BLE_DISCONNECT_STOP_RECONNECT;
            } else {
                status = WALLPAPER_BLE_DISCONNECT_STOP_BLOCKED;
            }
        } else if (wallpaper_ble_stop_quiescence_try_seal(
                       &mutable_transport->stop_quiescence,
                       transport_generation, true) &&
                   wallpaper_ble_notify_guard_try_seal_idle(
                       &mutable_transport->notify_guard)) {
            status = WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT;
        }
        portEXIT_CRITICAL(&mutable_transport->candidate_lock);
    }
    portEXIT_CRITICAL(&mutable_transport->disconnect_recovery_lock);
    return status;
}

static bool owner_identity_to_ble_addr(
    wallpaper_owner_identity_t identity, ble_addr_t *address)
{
    if (address == NULL || identity.length != 7U ||
        (identity.bytes[0] != BLE_ADDR_PUBLIC &&
         identity.bytes[0] != BLE_ADDR_RANDOM)) {
        return false;
    }
    memset(address, 0, sizeof(*address));
    address->type = identity.bytes[0];
    memcpy(address->val, &identity.bytes[1], sizeof(address->val));
    return true;
}

static void security_record_from_store(
    const struct ble_store_value_sec *value,
    wallpaper_rebind_security_record_t *record)
{
    memset(record, 0, sizeof(*record));
    record->peer_address_type = value->peer_addr.type;
    memcpy(
        record->peer_address, value->peer_addr.val,
        sizeof(record->peer_address));
    record->bond_count = value->bond_count;
    record->key_size = value->key_size;
    record->ediv = value->ediv;
    record->rand_num = value->rand_num;
    memcpy(record->ltk, value->ltk, sizeof(record->ltk));
    memcpy(record->irk, value->irk, sizeof(record->irk));
    memcpy(record->csrk, value->csrk, sizeof(record->csrk));
    record->sign_counter = value->sign_counter;
    record->ltk_present = value->ltk_present != 0U;
    record->irk_present = value->irk_present != 0U;
    record->csrk_present = value->csrk_present != 0U;
    record->authenticated = value->authenticated != 0U;
    record->secure_connections = value->sc != 0U;
}

static bool security_record_to_store(
    const wallpaper_rebind_security_record_t *record,
    struct ble_store_value_sec *value)
{
    if (record == NULL || value == NULL ||
        (record->peer_address_type != BLE_ADDR_PUBLIC &&
         record->peer_address_type != BLE_ADDR_RANDOM) ||
        record->key_size < 7U || record->key_size > 16U ||
        (!record->ltk_present && !record->irk_present &&
         !record->csrk_present)) {
        return false;
    }
    memset(value, 0, sizeof(*value));
    value->peer_addr.type = record->peer_address_type;
    memcpy(
        value->peer_addr.val, record->peer_address,
        sizeof(value->peer_addr.val));
    value->bond_count = record->bond_count;
    value->key_size = record->key_size;
    value->ediv = record->ediv;
    value->rand_num = record->rand_num;
    memcpy(value->ltk, record->ltk, sizeof(value->ltk));
    memcpy(value->irk, record->irk, sizeof(value->irk));
    memcpy(value->csrk, record->csrk, sizeof(value->csrk));
    value->sign_counter = record->sign_counter;
    value->ltk_present = record->ltk_present ? 1U : 0U;
    value->irk_present = record->irk_present ? 1U : 0U;
    value->csrk_present = record->csrk_present ? 1U : 0U;
    value->authenticated = record->authenticated ? 1U : 0U;
    value->sc = record->secure_connections ? 1U : 0U;
    return true;
}

static bool security_records_equal(
    const wallpaper_rebind_security_record_t *left,
    const wallpaper_rebind_security_record_t *right)
{
    return left != NULL && right != NULL &&
           left->peer_address_type == right->peer_address_type &&
           memcmp(
               left->peer_address, right->peer_address,
               sizeof(left->peer_address)) == 0 &&
           left->bond_count == right->bond_count &&
           left->key_size == right->key_size &&
           left->ediv == right->ediv &&
           left->rand_num == right->rand_num &&
           memcmp(left->ltk, right->ltk, sizeof(left->ltk)) == 0 &&
           memcmp(left->irk, right->irk, sizeof(left->irk)) == 0 &&
           memcmp(left->csrk, right->csrk, sizeof(left->csrk)) == 0 &&
           left->sign_counter == right->sign_counter &&
           left->ltk_present == right->ltk_present &&
           left->irk_present == right->irk_present &&
           left->csrk_present == right->csrk_present &&
           left->authenticated == right->authenticated &&
           left->secure_connections == right->secure_connections;
}

static struct ble_store_key_sec security_key(ble_addr_t address)
{
    return (struct ble_store_key_sec){
        .peer_addr = address,
        .idx = 0U,
    };
}

bool wallpaper_ble_transport_snapshot_bond(
    wallpaper_ble_transport_t *transport,
    wallpaper_owner_identity_t owner,
    wallpaper_rebind_journal_record_t *snapshot)
{
    ble_addr_t address;
    if (transport == NULL || !transport->initialized ||
        snapshot == NULL ||
        !owner_identity_to_ble_addr(owner, &address)) {
        return false;
    }
    const struct ble_store_key_sec key = security_key(address);
    struct ble_store_value_sec our_sec = {0};
    struct ble_store_value_sec peer_sec = {0};
    if (!bond_store_lock(transport)) {
        return false;
    }

    const int our_result = ble_store_read_our_sec(&key, &our_sec);
    const int peer_result =
        ble_store_read_peer_sec(&key, &peer_sec);
    const bool found = our_result == 0 && peer_result == 0;
    if (found) {
        memset(snapshot, 0, sizeof(*snapshot));
        snapshot->owner = owner;
        security_record_from_store(&our_sec, &snapshot->our_sec);
        security_record_from_store(&peer_sec, &snapshot->peer_sec);
        snapshot->our_sec_present = true;
        snapshot->peer_sec_present = true;
    }
    bond_store_unlock(transport);
    return found;
}

bool wallpaper_ble_transport_restore_bond(
    wallpaper_ble_transport_t *transport,
    const wallpaper_rebind_journal_record_t *snapshot)
{
    ble_addr_t address;
    struct ble_store_value_sec expected_our = {0};
    struct ble_store_value_sec expected_peer = {0};
    if (transport == NULL || !transport->initialized ||
        snapshot == NULL || !snapshot->our_sec_present ||
        !snapshot->peer_sec_present ||
        !owner_identity_to_ble_addr(snapshot->owner, &address) ||
        !security_record_to_store(
            &snapshot->our_sec, &expected_our) ||
        !security_record_to_store(
            &snapshot->peer_sec, &expected_peer) ||
        ble_addr_cmp(&expected_our.peer_addr, &address) != 0 ||
        ble_addr_cmp(&expected_peer.peer_addr, &address) != 0) {
        return false;
    }

    const struct ble_store_key_sec key = security_key(address);
    struct ble_store_value_sec verified_our = {0};
    struct ble_store_value_sec verified_peer = {0};
    if (!bond_store_lock(transport)) {
        return false;
    }
    int result;
    result = ble_store_write_our_sec(&expected_our);
    if (result == 0) {
        result = ble_store_write_peer_sec(&expected_peer);
    }
    if (result == 0) {
        result = ble_store_read_our_sec(&key, &verified_our);
    }
    if (result == 0) {
        result = ble_store_read_peer_sec(&key, &verified_peer);
    }
    wallpaper_rebind_security_record_t actual_our = {0};
    wallpaper_rebind_security_record_t actual_peer = {0};
    wallpaper_rebind_security_record_t canonical_our =
        snapshot->our_sec;
    wallpaper_rebind_security_record_t canonical_peer =
        snapshot->peer_sec;
    bool restored = result == 0;
    if (restored) {
        security_record_from_store(&verified_our, &actual_our);
        security_record_from_store(&verified_peer, &actual_peer);
        /* The pinned store assigns fresh monotonic eviction metadata. */
        canonical_our.bond_count = actual_our.bond_count;
        canonical_peer.bond_count = actual_peer.bond_count;
        restored = security_records_equal(
                       &canonical_our, &actual_our) &&
                   security_records_equal(
                       &canonical_peer, &actual_peer);
    }
    bond_store_unlock(transport);
    return restored;
}

bool wallpaper_ble_transport_delete_bond(
    wallpaper_ble_transport_t *transport,
    wallpaper_owner_identity_t identity)
{
    ble_addr_t address;
    if (transport == NULL || !transport->initialized ||
        !owner_identity_to_ble_addr(identity, &address)) {
        return false;
    }
    if (!bond_store_lock(transport)) {
        return false;
    }
    const int result = ble_store_util_delete_peer(&address);
    bond_store_unlock(transport);
    return result == 0;
}

bool wallpaper_ble_transport_bond_exists(
    wallpaper_ble_transport_t *transport,
    wallpaper_owner_identity_t identity)
{
    ble_addr_t address;
    if (transport == NULL || !transport->initialized ||
        !owner_identity_to_ble_addr(identity, &address)) {
        return false;
    }
    const struct ble_store_key_sec key = security_key(address);
    struct ble_store_value_sec our_sec = {0};
    struct ble_store_value_sec peer_sec = {0};
    if (!bond_store_lock(transport)) {
        return false;
    }
    const int our_result = ble_store_read_our_sec(&key, &our_sec);
    const int peer_result =
        ble_store_read_peer_sec(&key, &peer_sec);
    bond_store_unlock(transport);
    return our_result == 0 && peer_result == 0;
}

typedef struct {
    ble_addr_t peers[WALLPAPER_BLE_PHYSICAL_BOND_CAPACITY];
    size_t count;
    bool overflow;
} wallpaper_ble_bond_set_t;

static int collect_security_peer(
    int object_type, union ble_store_value *value, void *cookie)
{
    wallpaper_ble_bond_set_t *set = cookie;
    if (set == NULL || value == NULL ||
        (object_type != BLE_STORE_OBJ_TYPE_OUR_SEC &&
         object_type != BLE_STORE_OBJ_TYPE_PEER_SEC)) {
        return BLE_HS_EINVAL;
    }
    for (size_t index = 0U; index < set->count; ++index) {
        if (ble_addr_cmp(
                &set->peers[index], &value->sec.peer_addr) == 0) {
            return 0;
        }
    }
    if (set->count >= WALLPAPER_BLE_PHYSICAL_BOND_CAPACITY) {
        set->overflow = true;
        return BLE_HS_ENOMEM;
    }
    set->peers[set->count++] = value->sec.peer_addr;
    return 0;
}

static bool collect_security_records(
    int object_type, wallpaper_ble_bond_set_t *set)
{
    memset(set, 0, sizeof(*set));
    const int result = ble_store_iterate(
        object_type, collect_security_peer, set);
    return result == 0 && !set->overflow;
}

static bool delete_non_owner_records(
    const wallpaper_ble_bond_set_t *set, bool owner_present,
    const ble_addr_t *owner)
{
    for (size_t index = 0U; index < set->count; ++index) {
        if ((!owner_present ||
             ble_addr_cmp(&set->peers[index], owner) != 0) &&
            ble_store_util_delete_peer(&set->peers[index]) != 0) {
            return false;
        }
    }
    return true;
}

static bool security_records_match_owner(
    const wallpaper_ble_bond_set_t *set, bool owner_present,
    const ble_addr_t *owner)
{
    for (size_t index = 0U; index < set->count; ++index) {
        if (!owner_present ||
            ble_addr_cmp(&set->peers[index], owner) != 0) {
            return false;
        }
    }
    return true;
}

bool wallpaper_ble_transport_reconcile_owner_bonds(
    wallpaper_ble_transport_t *transport, bool owner_present,
    wallpaper_owner_identity_t owner)
{
    ble_addr_t owner_address = {0};
    if (transport == NULL || !transport->initialized ||
        (owner_present &&
         !owner_identity_to_ble_addr(owner, &owner_address))) {
        return false;
    }

    wallpaper_ble_bond_set_t our_records;
    wallpaper_ble_bond_set_t peer_records;
    if (!bond_store_lock(transport)) {
        return false;
    }
    const bool reconciled =
        collect_security_records(
            BLE_STORE_OBJ_TYPE_OUR_SEC, &our_records) &&
        collect_security_records(
            BLE_STORE_OBJ_TYPE_PEER_SEC, &peer_records) &&
        delete_non_owner_records(
            &our_records, owner_present, &owner_address) &&
        delete_non_owner_records(
            &peer_records, owner_present, &owner_address) &&
        collect_security_records(
            BLE_STORE_OBJ_TYPE_OUR_SEC, &our_records) &&
        collect_security_records(
            BLE_STORE_OBJ_TYPE_PEER_SEC, &peer_records) &&
        security_records_match_owner(
            &our_records, owner_present, &owner_address) &&
        security_records_match_owner(
            &peer_records, owner_present, &owner_address);
    bond_store_unlock(transport);
    return reconciled;
}

bool wallpaper_ble_transport_factory_reset(
    wallpaper_ble_transport_t *transport)
{
    if (transport == NULL || !transport->initialized) {
        return false;
    }
    if (atomic_load_explicit(
            &transport->active_session_epoch,
            memory_order_acquire) != 0U) {
        const bool stopped =
            wallpaper_ble_transport_stop_advertising(transport);
        if (!stopped) {
            return false;
        }
    }
    wallpaper_ble_transport_disconnect(transport);
    if (!bond_store_lock(transport)) {
        return false;
    }
    const int result = ble_store_clear();
    bond_store_unlock(transport);
    return result == 0;
}
