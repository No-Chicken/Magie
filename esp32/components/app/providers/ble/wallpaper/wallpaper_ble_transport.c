#include "wallpaper_ble_transport.h"

#include <inttypes.h>
#include <string.h>

#include "esp_log.h"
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

static const char k_device_info[] = "EEPaki Wallpaper Transfer v1";
static const char *const k_tag = "wallpaper_ble";
static wallpaper_ble_transport_t *s_transport;

void ble_store_config_init(void);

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

static void release_advertising_callback_contexts(
    wallpaper_ble_transport_t *transport)
{
    portENTER_CRITICAL(&transport->callback_context_lock);
    for (size_t index = 0U;
         index < WALLPAPER_BLE_CALLBACK_CONTEXT_COUNT; ++index) {
        wallpaper_ble_callback_context_t *context =
            &transport->callback_contexts[index];
        if (context->in_use &&
            context->connection_incarnation == 0U) {
            memset(context, 0, sizeof(*context));
        }
    }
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
            memset(context, 0, sizeof(*context));
            break;
        }
    }
    portEXIT_CRITICAL(&transport->callback_context_lock);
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
    wallpaper_ble_event_t event_value = {
        .connection_handle = connection_handle,
    };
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

static bool start_advertising_now(wallpaper_ble_transport_t *transport);
static void resume_advertising_after_notification(
    wallpaper_ble_transport_t *transport);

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
            event_value.type = WALLPAPER_BLE_EVENT_CONNECTED;
            event_value.connection_handle = event->connect.conn_handle;
            if (!stamp_gap_event(
                    transport, callback_generation, &event_value)) {
                const int termination_result = ble_gap_terminate(
                    event->connect.conn_handle,
                    BLE_ERR_REM_USER_CONN_TERM);
                if (termination_result == BLE_HS_ENOTCONN) {
                    release_callback_context(callback_context);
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
                    release_callback_context(callback_context);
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
                ble_gap_set_event_cb(
                    event->connect.conn_handle,
                    wallpaper_ble_gap_event_callback,
                    connection_context) != 0) {
                release_callback_context(connection_context);
                (void)wallpaper_ble_fence_disconnect(
                    &transport->fence, connection_stamp);
                const int termination_result = ble_gap_terminate(
                    event->connect.conn_handle,
                    BLE_ERR_REM_USER_CONN_TERM);
                if (termination_result == BLE_HS_ENOTCONN) {
                    release_callback_context(callback_context);
                    if (callback_generation ==
                            wallpaper_ble_transport_generation(
                                transport) &&
                        atomic_load_explicit(
                            &transport->advertising_requested,
                            memory_order_acquire)) {
                        (void)start_advertising_now(transport);
                    }
                }
                return 0;
            }
            release_callback_context(callback_context);
            event_value.connection_incarnation =
                connection_stamp.connection_incarnation;
            clear_authorization(transport);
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
            if (xQueueSend(
                    transport->event_queue, &event_value, 0) != pdTRUE) {
                record_callback_overflow(
                    transport, event_value.transport_generation);
            }
            (void)ble_gap_security_initiate(event->connect.conn_handle);
        } else {
            release_callback_context(callback_context);
            if (callback_generation ==
                    atomic_load_explicit(
                        &transport->transport_generation,
                        memory_order_acquire) &&
                atomic_load_explicit(
                    &transport->advertising_requested,
                    memory_order_acquire)) {
                (void)start_advertising_now(transport);
            }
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
        if (event->enc_change.status == 0) {
            if (ble_gap_conn_find(
                    event->enc_change.conn_handle, &descriptor) == 0) {
                (void)peer_from_descriptor(
                    &descriptor, &event_value.peer,
                    &event_value.security);
            }
        } else if (latch_authentication_failure(
                       transport, &event_value)) {
            return 0;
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
            release_callback_context(callback_context);
            return 0;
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
        const bool notify_disconnect_started =
            wallpaper_ble_notify_guard_disconnect_begin(
                &transport->notify_guard);
        atomic_store_explicit(
            &transport->connection_handle,
            BLE_HS_CONN_HANDLE_NONE, memory_order_release);
        clear_authorization(transport);
        atomic_store_explicit(
            &transport->connection_generation, 0U,
            memory_order_release);
        atomic_store_explicit(
            &transport->connection_session_epoch, 0U,
            memory_order_release);
        (void)wallpaper_ble_fence_disconnect(
            &transport->fence, disconnected_stamp);
        if (xQueueSend(
                transport->event_queue, &event_value, 0) != pdTRUE) {
            record_callback_overflow(
                transport, event_value.transport_generation);
        }
        release_callback_context(callback_context);
        const bool restart_now =
            notify_disconnect_started &&
            wallpaper_ble_notify_guard_disconnect_finish(
                &transport->notify_guard);
        if (restart_now) {
            resume_advertising_after_notification(transport);
        }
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
        }
        return 0;
    }
    if (event->type == BLE_GAP_EVENT_PASSKEY_ACTION) {
        event_value.type = WALLPAPER_BLE_EVENT_PASSKEY_DISPLAYED;
        event_value.connection_handle = event->passkey.conn_handle;
        if (!stamp_bound_gap_event(
                callback_context, event_value.connection_handle,
                &event_value)) {
            return BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
        }
        if (xQueueSend(
                transport->event_queue, &event_value, 0) != pdTRUE) {
            record_callback_overflow(
                transport, event_value.transport_generation);
        }
        if (event->passkey.params.action == BLE_SM_IOACT_DISP &&
            atomic_load_explicit(
                &transport->passkey_valid, memory_order_acquire)) {
            struct ble_sm_io input = {
                .action = BLE_SM_IOACT_DISP,
                .passkey = atomic_load_explicit(
                    &transport->passkey, memory_order_acquire),
            };
            return ble_sm_inject_io(
                event->passkey.conn_handle, &input);
        }
        return BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
    }
    if (event->type == BLE_GAP_EVENT_REPEAT_PAIRING) {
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
    }
}

static bool start_advertising_now(wallpaper_ble_transport_t *transport)
{
    const uint32_t transport_generation = atomic_load_explicit(
        &transport->transport_generation, memory_order_acquire);
    const uint64_t session_epoch = atomic_load_explicit(
        &transport->active_session_epoch, memory_order_acquire);
    if (transport_generation == 0U ||
        session_epoch == 0U) {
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

static void resume_advertising_after_notification(
    wallpaper_ble_transport_t *transport)
{
    if (!atomic_load_explicit(
            &transport->advertising_requested,
            memory_order_acquire) ||
        atomic_load_explicit(
            &transport->active_session_epoch,
            memory_order_acquire) == 0U ||
        !wallpaper_ble_notify_guard_open(
            &transport->notify_guard)) {
        return;
    }
    if (atomic_load_explicit(
            &transport->host_ready, memory_order_acquire)) {
        (void)start_advertising_now(transport);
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
    atomic_store_explicit(
        &transport->host_ready, true, memory_order_release);
    if (atomic_load_explicit(
            &transport->advertising_requested,
            memory_order_acquire)) {
        (void)start_advertising_now(transport);
    }
}

static void host_reset_callback(int reason)
{
    ESP_LOGE(k_tag, "NimBLE host reset: %d", reason);
    if (s_transport != NULL) {
        atomic_store_explicit(
            &s_transport->host_ready, false, memory_order_release);
    }
}

static void host_task(void *arg)
{
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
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
    wallpaper_ble_fence_init(&transport->fence);
    wallpaper_ble_notify_guard_init(&transport->notify_guard);
    atomic_init(
        &transport->connection_handle, BLE_HS_CONN_HANDLE_NONE);
    atomic_init(
        &transport->authorized_connection_handle,
        BLE_HS_CONN_HANDLE_NONE);
    atomic_init(&transport->active_session_epoch, 0U);
    atomic_init(&transport->connection_session_epoch, 0U);
    atomic_init(&transport->transport_generation, 0U);
    atomic_init(&transport->connection_generation, 0U);
    atomic_init(&transport->passkey, 0U);
    atomic_init(&transport->passkey_valid, false);
    atomic_init(&transport->host_ready, false);
    atomic_init(&transport->advertising_requested, false);
    if (wallpaper_protocol_encode_capabilities(
            transport->capabilities_value,
            sizeof(transport->capabilities_value)) !=
        WALLPAPER_CAPABILITIES_BYTES) {
        return ESP_FAIL;
    }
    transport->status_length = WALLPAPER_STATUS_FRAME_BYTES;
    transport->event_queue = xQueueCreate(
        WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH,
        sizeof(wallpaper_ble_event_t));
    if (transport->event_queue == NULL) {
        return ESP_ERR_NO_MEM;
    }

    esp_err_t error = nimble_port_init();
    if (error != ESP_OK) {
        vQueueDelete(transport->event_queue);
        transport->event_queue = NULL;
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
        s_transport = NULL;
        (void)nimble_port_deinit();
        vQueueDelete(transport->event_queue);
        transport->event_queue = NULL;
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
    wallpaper_ble_transport_stop_advertising(transport);
    wallpaper_ble_transport_disconnect(transport);
    if (wallpaper_ble_notify_guard_in_flight(
            &transport->notify_guard) != 0U) {
        return ESP_ERR_INVALID_STATE;
    }
    (void)nimble_port_stop();
    (void)nimble_port_deinit();
    if (transport->event_queue != NULL) {
        vQueueDelete(transport->event_queue);
    }
    if (s_transport == transport) {
        s_transport = NULL;
    }
    memset(transport, 0, sizeof(*transport));
    return ESP_OK;
}

bool wallpaper_ble_transport_start_advertising(
    wallpaper_ble_transport_t *transport,
    bool pairing_enabled, uint32_t passkey,
    uint64_t session_epoch)
{
    if (transport == NULL || !transport->initialized ||
        session_epoch == 0U ||
        (pairing_enabled && passkey > 999999U)) {
        return false;
    }
    atomic_store_explicit(
        &transport->active_session_epoch, 0U,
        memory_order_release);
    clear_authorization(transport);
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
    (void)xQueueReset(transport->event_queue);
    portENTER_CRITICAL(&transport->status_lock);
    transport->status_length = WALLPAPER_STATUS_FRAME_BYTES;
    portEXIT_CRITICAL(&transport->status_lock);
    atomic_store_explicit(
        &transport->active_session_epoch,
        session_epoch, memory_order_release);
    atomic_store_explicit(
        &transport->passkey, passkey, memory_order_release);
    atomic_store_explicit(
        &transport->passkey_valid,
        pairing_enabled, memory_order_release);
    atomic_store_explicit(
        &transport->advertising_requested, true,
        memory_order_release);
    if (!wallpaper_ble_notify_guard_open(
            &transport->notify_guard)) {
        atomic_store_explicit(
            &transport->advertising_requested, false,
            memory_order_release);
        wallpaper_ble_fence_end_session(&transport->fence);
        atomic_store_explicit(
            &transport->active_session_epoch, 0U,
            memory_order_release);
        return false;
    }
    return !atomic_load_explicit(
               &transport->host_ready, memory_order_acquire) ||
           start_advertising_now(transport);
}

void wallpaper_ble_transport_stop_advertising(
    wallpaper_ble_transport_t *transport)
{
    if (transport == NULL || !transport->initialized) {
        return;
    }
    atomic_store_explicit(
        &transport->advertising_requested, false,
        memory_order_release);
    wallpaper_ble_notify_guard_close(&transport->notify_guard);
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
    atomic_store_explicit(
        &transport->connection_generation, 0U,
        memory_order_release);
    atomic_store_explicit(
        &transport->connection_session_epoch, 0U,
        memory_order_release);
    clear_authorization(transport);
    clear_authentication_failure_latch(transport);
    (void)xQueueReset(transport->event_queue);
    atomic_store_explicit(
        &transport->passkey_valid, false, memory_order_release);
    const int result = ble_gap_adv_stop();
    if (result == 0) {
        /*
         * Legacy NimBLE's explicit adv_stop resets the procedure without
         * emitting ADV_COMPLETE, so the application owns this reclamation.
         */
        release_advertising_callback_contexts(transport);
    }
    if (result != 0 && result != BLE_HS_EALREADY) {
        ESP_LOGW(k_tag, "advertising stop failed: %d", result);
    }
}

void wallpaper_ble_transport_disconnect(
    wallpaper_ble_transport_t *transport)
{
    if (transport == NULL || !transport->initialized) {
        return;
    }
    const uint16_t connection_handle = atomic_exchange_explicit(
        &transport->connection_handle, BLE_HS_CONN_HANDLE_NONE,
        memory_order_acq_rel);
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
        if (event->session_epoch == expected_session_epoch &&
            event->transport_generation == generation) {
            return true;
        }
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
    return wallpaper_ble_fence_is_current(
        &transport->fence,
        (wallpaper_ble_stamp_t){
            .session_epoch = event->session_epoch,
            .connection_incarnation =
                event->connection_incarnation,
            .transport_generation =
                event->transport_generation,
            .connection_handle = event->connection_handle,
        });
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
        resume_advertising_after_notification(transport);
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
        resume_advertising_after_notification(transport);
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
        resume_advertising_after_notification(transport);
    }
    return true;
}

bool wallpaper_ble_transport_factory_reset(
    wallpaper_ble_transport_t *transport)
{
    if (transport == NULL || !transport->initialized) {
        return false;
    }
    wallpaper_ble_transport_stop_advertising(transport);
    wallpaper_ble_transport_disconnect(transport);
    return ble_store_clear() == 0;
}
