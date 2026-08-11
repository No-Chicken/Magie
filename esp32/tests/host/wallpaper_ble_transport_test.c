#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "fake_ble_runtime.h"
#include "wallpaper_ble_transport.h"
#include "wallpaper_io_auth_loss.h"

#define TEST_CONNECTION_HANDLE 7U
#define TEST_SESSION_EPOCH UINT64_C(41)

static const uint8_t k_owner_address[6] = {1U, 2U, 3U, 4U, 5U, 6U};
static const uint8_t k_other_address[6] = {9U, 8U, 7U, 6U, 5U, 4U};

typedef struct {
    unsigned abort_calls;
    unsigned publish_calls;
    unsigned release_calls;
    unsigned refresh_calls;
    bool reservation_active;
} queue_full_auth_fixture_t;

static void queue_full_storage_abort(void *ctx)
{
    queue_full_auth_fixture_t *fixture = ctx;
    fixture->abort_calls++;
    fixture->reservation_active = false;
}

static void queue_full_publish_aborted(
    void *ctx, const wallpaper_status_frame_t *status)
{
    queue_full_auth_fixture_t *fixture = ctx;
    assert(!fixture->reservation_active);
    assert(status->opcode == WALLPAPER_OP_ABORTED);
    fixture->publish_calls++;
}

static void queue_full_release_owner(void *ctx)
{
    queue_full_auth_fixture_t *fixture = ctx;
    fixture->release_calls++;
}

static void queue_full_refresh_storage_info(void *ctx)
{
    queue_full_auth_fixture_t *fixture = ctx;
    fixture->refresh_calls++;
}

static wallpaper_ble_event_t take_event(
    wallpaper_ble_transport_t *transport)
{
    wallpaper_ble_event_t event;
    assert(wallpaper_ble_transport_take_event(
        transport, TEST_SESSION_EPOCH, &event));
    return event;
}

static void fill_event_queue(
    wallpaper_ble_transport_t *transport,
    wallpaper_ble_event_type_t type, size_t count)
{
    const wallpaper_ble_event_t filler = {
        .type = type,
        .session_epoch = TEST_SESSION_EPOCH,
        .transport_generation =
            wallpaper_ble_transport_generation(transport),
    };
    assert(count <= WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH);
    for (size_t index = 0U; index < count; ++index) {
        assert(xQueueSend(transport->event_queue, &filler, 0U) == pdTRUE);
    }
}

static void restart_session_during_queue_send(void *ctx)
{
    wallpaper_ble_transport_t *transport = ctx;
    wallpaper_ble_transport_stop_advertising(transport);
    assert(wallpaper_ble_transport_start_advertising(
        transport, false, 0U, TEST_SESSION_EPOCH));
}

static wallpaper_ble_event_t connect_and_authorize_owner(
    wallpaper_ble_transport_t *transport)
{
    fake_ble_set_connection(
        TEST_CONNECTION_HANDLE, 1U, k_owner_address, true);
    fake_ble_emit_connect(TEST_CONNECTION_HANDLE);
    wallpaper_ble_event_t event = take_event(transport);
    assert(event.type == WALLPAPER_BLE_EVENT_CONNECTED);
    fake_ble_emit_encryption_change(TEST_CONNECTION_HANDLE, 0);
    event = take_event(transport);
    assert(event.type == WALLPAPER_BLE_EVENT_SECURED);
    assert(event.security.encrypted);
    assert(event.security.authenticated);
    assert(event.security.bonded);
    assert(event.security.secure_connections);
    wallpaper_ble_transport_authorize_connection(
        transport, event.connection_handle,
        event.connection_incarnation, event.peer, true);
    return event;
}

static esp_err_t deinit_after_fenced_active_session(
    wallpaper_ble_transport_t *transport)
{
    esp_err_t result = wallpaper_ble_transport_deinit(transport);
    if (result == ESP_ERR_INVALID_STATE) {
        /*
         * Active transports must be stopped by the worker's quiescence
         * protocol.  These transport-unit cases exercise callbacks rather
         * than that worker protocol, so fence the session before cleanup.
         */
        atomic_store_explicit(
            &transport->active_session_epoch, 0U,
            memory_order_release);
        result = wallpaper_ble_transport_deinit(transport);
    }
    return result;
}

#define wallpaper_ble_transport_deinit deinit_after_fenced_active_session

static void test_storage_info_transport_behavior(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    const fake_ble_registered_characteristic_t *status_characteristic =
        fake_ble_registered_characteristic(3U);
    const fake_ble_registered_characteristic_t *storage_characteristic =
        fake_ble_registered_characteristic(6U);
    assert(status_characteristic != NULL);
    assert(storage_characteristic != NULL);
    assert(status_characteristic->value_handle != 0U);
    assert(storage_characteristic->value_handle != 0U);
    assert(status_characteristic->value_handle !=
           storage_characteristic->value_handle);
    assert(status_characteristic->cccd_handle != 0U);
    assert(storage_characteristic->cccd_handle != 0U);
    assert(status_characteristic->cccd_handle !=
           storage_characteristic->cccd_handle);
    assert(transport.status_value_handle ==
           status_characteristic->value_handle);
    assert(transport.storage_info_value_handle ==
           storage_characteristic->value_handle);
    assert(storage_characteristic->flags ==
           (BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY |
            BLE_GATT_CHR_F_READ_ENC |
            BLE_GATT_CHR_F_READ_AUTHEN));
    assert(storage_characteristic->access_cb != NULL);
    assert(storage_characteristic->arg != NULL);
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));

    uint8_t storage_info[WALLPAPER_STORAGE_INFO_BYTES];
    for (size_t index = 0U; index < sizeof(storage_info); ++index) {
        storage_info[index] = (uint8_t)(index * 13U + 5U);
    }
    assert(wallpaper_ble_transport_publish_storage_info(
        &transport, storage_info, sizeof(storage_info)));
    assert(fake_ble_notification_count() == 0U);

    const wallpaper_ble_event_t owner =
        connect_and_authorize_owner(&transport);

    struct os_mbuf output = {0};
    struct ble_gatt_access_ctxt read = {
        .op = BLE_GATT_ACCESS_OP_READ_CHR,
        .om = &output,
    };
    assert(storage_characteristic->access_cb(
               TEST_CONNECTION_HANDLE,
               storage_characteristic->value_handle,
               &read, storage_characteristic->arg) == 0);
    assert(output.length == sizeof(storage_info));
    assert(memcmp(output.bytes, storage_info, sizeof(storage_info)) == 0);

    fake_ble_set_connection(
        TEST_CONNECTION_HANDLE, 1U, k_other_address, true);
    output.length = 0U;
    assert(storage_characteristic->access_cb(
               TEST_CONNECTION_HANDLE,
               storage_characteristic->value_handle,
               &read, storage_characteristic->arg) ==
           BLE_ATT_ERR_INSUFFICIENT_AUTHOR);
    fake_ble_set_connection(
        TEST_CONNECTION_HANDLE, 1U, k_owner_address, false);
    assert(storage_characteristic->access_cb(
               TEST_CONNECTION_HANDLE,
               storage_characteristic->value_handle,
               &read, storage_characteristic->arg) ==
           BLE_ATT_ERR_INSUFFICIENT_AUTHEN);
    fake_ble_set_connection(
        TEST_CONNECTION_HANDLE, 1U, k_owner_address, true);

    fake_ble_emit_subscribe(
        TEST_CONNECTION_HANDLE,
        storage_characteristic->value_handle, true);
    assert(transport.storage_info_notify_subscribed);
    assert(!transport.status_notify_subscribed);
    assert(wallpaper_ble_transport_publish_storage_info(
        &transport, storage_info, sizeof(storage_info)));
    assert(fake_ble_notification_count() == 1U);
    assert(fake_ble_last_notification_handle() ==
           storage_characteristic->value_handle);
    assert(fake_ble_last_notification_length() == sizeof(storage_info));
    assert(memcmp(
               fake_ble_last_notification_bytes(), storage_info,
               sizeof(storage_info)) == 0);

    uint8_t status[WALLPAPER_STATUS_FRAME_BYTES] = {0};
    assert(!wallpaper_ble_transport_publish_status(
        &transport, status, sizeof(status)));
    assert(fake_ble_notification_count() == 1U);

    fake_ble_emit_subscribe(
        TEST_CONNECTION_HANDLE,
        storage_characteristic->value_handle, false);
    assert(wallpaper_ble_transport_publish_storage_info(
        &transport, storage_info, sizeof(storage_info)));
    assert(fake_ble_notification_count() == 1U);

    fake_ble_emit_subscribe(
        TEST_CONNECTION_HANDLE,
        storage_characteristic->value_handle, true);
    transport.authorized_stamp.transport_generation--;
    assert(wallpaper_ble_transport_publish_storage_info(
        &transport, storage_info, sizeof(storage_info)));
    assert(fake_ble_notification_count() == 1U);
    transport.authorized_stamp.transport_generation++;

    fake_ble_set_connection(
        TEST_CONNECTION_HANDLE, 1U, k_other_address, true);
    assert(wallpaper_ble_transport_publish_storage_info(
        &transport, storage_info, sizeof(storage_info)));
    assert(fake_ble_notification_count() == 1U);
    fake_ble_set_connection(
        TEST_CONNECTION_HANDLE, 1U, k_owner_address, false);
    assert(wallpaper_ble_transport_publish_storage_info(
        &transport, storage_info, sizeof(storage_info)));
    assert(fake_ble_notification_count() == 1U);

    fake_ble_set_connection(
        TEST_CONNECTION_HANDLE, 1U, k_owner_address, true);
    assert(owner.peer.length == 7U);
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_status_storage_and_rebind_cccds_are_independent(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    const fake_ble_registered_characteristic_t *status =
        fake_ble_registered_characteristic(3U);
    const fake_ble_registered_characteristic_t *storage =
        fake_ble_registered_characteristic(6U);
    const fake_ble_registered_characteristic_t *rebind =
        fake_ble_registered_characteristic(7U);
    assert(status != NULL && storage != NULL && rebind != NULL);
    assert(status->value_handle != storage->value_handle);
    assert(status->value_handle != rebind->value_handle);
    assert(storage->value_handle != rebind->value_handle);
    assert(status->cccd_handle != storage->cccd_handle);
    assert(status->cccd_handle != rebind->cccd_handle);
    assert(storage->cccd_handle != rebind->cccd_handle);
    assert(rebind->flags ==
           (BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_NOTIFY));
    assert(transport.rebind_value_handle == rebind->value_handle);
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));
    const wallpaper_ble_event_t owner =
        connect_and_authorize_owner(&transport);

    fake_ble_emit_subscribe(
        TEST_CONNECTION_HANDLE, status->value_handle, true);
    assert(transport.status_notify_subscribed);
    assert(!transport.storage_info_notify_subscribed);
    assert(!transport.rebind_notify_subscribed);
    fake_ble_emit_subscribe(
        TEST_CONNECTION_HANDLE, storage->value_handle, true);
    assert(transport.status_notify_subscribed);
    assert(transport.storage_info_notify_subscribed);
    assert(!transport.rebind_notify_subscribed);
    fake_ble_emit_subscribe(
        TEST_CONNECTION_HANDLE, rebind->value_handle, true);
    assert(transport.status_notify_subscribed);
    assert(transport.storage_info_notify_subscribed);
    assert(transport.rebind_notify_subscribed);

    fake_ble_emit_subscribe(
        TEST_CONNECTION_HANDLE, status->value_handle, false);
    assert(!transport.status_notify_subscribed);
    assert(transport.storage_info_notify_subscribed);
    assert(transport.rebind_notify_subscribed);
    fake_ble_emit_subscribe(
        TEST_CONNECTION_HANDLE, storage->value_handle, false);
    assert(!transport.status_notify_subscribed);
    assert(!transport.storage_info_notify_subscribed);
    assert(transport.rebind_notify_subscribed);

    const wallpaper_rebind_candidate_t candidate = {
        .session_epoch = owner.session_epoch,
        .connection_incarnation = owner.connection_incarnation,
        .transport_generation = owner.transport_generation,
        .connection_handle = owner.connection_handle,
        .peer = owner.peer,
    };
    const uint8_t rebind_status[WALLPAPER_REBIND_STATUS_BYTES] = {0};
    assert(wallpaper_ble_transport_publish_rebind_status(
        &transport, &candidate, rebind_status));
    assert(fake_ble_notification_count() == 1U);
    assert(fake_ble_last_notification_handle() == rebind->value_handle);

    uint8_t storage_info[WALLPAPER_STORAGE_INFO_BYTES] = {0};
    fake_ble_emit_subscribe(
        TEST_CONNECTION_HANDLE, storage->value_handle, true);
    assert(transport.storage_info_notify_subscribed);
    assert(transport.rebind_notify_subscribed);
    assert(wallpaper_ble_transport_publish_storage_info(
        &transport, storage_info, sizeof(storage_info)));
    assert(fake_ble_notification_count() == 2U);
    assert(fake_ble_last_notification_handle() == storage->value_handle);

    fake_ble_emit_subscribe(
        TEST_CONNECTION_HANDLE, rebind->value_handle, false);
    assert(transport.storage_info_notify_subscribed);
    assert(!transport.rebind_notify_subscribed);
    assert(wallpaper_ble_transport_publish_storage_info(
        &transport, storage_info, sizeof(storage_info)));
    assert(fake_ble_notification_count() == 3U);
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_suffix07_exact_request_precedes_owner_gate(void)
{
    static const uint8_t request[WALLPAPER_REBIND_REQUEST_BYTES] = {
        0x45U, 0x45U, 0x50U, 0x52U, 0x01U, 0x01U, 0x10U, 0x00U,
        0x01U, 0x02U, 0x03U, 0x04U, 0x05U, 0x06U, 0x07U, 0x08U,
        0x09U, 0x0aU, 0x0bU, 0x0cU, 0x0dU, 0x0eU, 0x0fU, 0x10U,
        0xdeU, 0x82U, 0x72U, 0xb2U,
    };
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    const fake_ble_registered_characteristic_t *control =
        fake_ble_registered_characteristic(1U);
    const fake_ble_registered_characteristic_t *rebind =
        fake_ble_registered_characteristic(7U);
    assert(control != NULL && rebind != NULL);
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));

    fake_ble_set_connection(
        TEST_CONNECTION_HANDLE, 1U, k_other_address, false);
    fake_ble_emit_connect(TEST_CONNECTION_HANDLE);
    const wallpaper_ble_event_t connected = take_event(&transport);
    assert(connected.type == WALLPAPER_BLE_EVENT_CONNECTED);
    assert(!connected.security.encrypted);

    struct os_mbuf input = {.length = sizeof(request)};
    memcpy(input.bytes, request, sizeof(request));
    struct ble_gatt_access_ctxt write = {
        .op = BLE_GATT_ACCESS_OP_WRITE_CHR,
        .om = &input,
    };
    assert(rebind->access_cb(
               TEST_CONNECTION_HANDLE, rebind->value_handle,
               &write, rebind->arg) == 0);
    const wallpaper_ble_event_t frame = take_event(&transport);
    assert(frame.type == WALLPAPER_BLE_EVENT_REBIND_FRAME);
    assert(frame.frame_length == WALLPAPER_REBIND_REQUEST_BYTES);
    assert(memcmp(frame.frame, request, sizeof(request)) == 0);
    assert(frame.session_epoch == connected.session_epoch);
    assert(frame.transport_generation == connected.transport_generation);
    assert(frame.connection_incarnation ==
           connected.connection_incarnation);
    assert(frame.connection_handle == connected.connection_handle);
    assert(frame.peer.length == connected.peer.length);
    assert(memcmp(frame.peer.bytes, connected.peer.bytes,
                  connected.peer.length) == 0);

    input.length = WALLPAPER_REBIND_REQUEST_BYTES - 1U;
    assert(rebind->access_cb(
               TEST_CONNECTION_HANDLE, rebind->value_handle,
               &write, rebind->arg) ==
           BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN);
    wallpaper_ble_event_t no_event = {0};
    assert(!wallpaper_ble_transport_take_event(
        &transport, TEST_SESSION_EPOCH, &no_event));
    input.length = sizeof(request);
    assert(control->access_cb(
               TEST_CONNECTION_HANDLE, control->value_handle,
               &write, control->arg) ==
           BLE_ATT_ERR_INSUFFICIENT_AUTHEN);
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_authentication_failure_is_identity_scoped(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));
    const wallpaper_ble_event_t owner =
        connect_and_authorize_owner(&transport);

    fake_ble_emit_encryption_change(TEST_CONNECTION_HANDLE, -1);
    wallpaper_ble_event_t failed = take_event(&transport);
    assert(failed.type == WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED);
    assert(failed.connection_handle == owner.connection_handle);
    assert(failed.connection_incarnation == owner.connection_incarnation);
    assert(failed.transport_generation == owner.transport_generation);
    assert(failed.session_epoch == owner.session_epoch);
    assert(failed.peer.length == owner.peer.length);
    assert(memcmp(
               failed.peer.bytes, owner.peer.bytes,
               owner.peer.length) == 0);
    assert(transport.authorized_peer_valid);
    assert(wallpaper_ble_transport_revoke_authorized_event(
        &transport, &failed));
    assert(!transport.authorized_peer_valid);
    assert(!wallpaper_ble_transport_revoke_authorized_event(
        &transport, &failed));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);

    fake_ble_reset();
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));
    fake_ble_set_connection(
        TEST_CONNECTION_HANDLE, 1U, k_other_address, false);
    fake_ble_emit_connect(TEST_CONNECTION_HANDLE);
    wallpaper_ble_event_t event = take_event(&transport);
    assert(event.type == WALLPAPER_BLE_EVENT_CONNECTED);
    fake_ble_emit_encryption_change(TEST_CONNECTION_HANDLE, -1);
    event = take_event(&transport);
    assert(event.type == WALLPAPER_BLE_EVENT_SECURED);
    assert(!transport.authorized_peer_valid);
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_authentication_failure_survives_full_callback_queue(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));
    const wallpaper_ble_event_t owner =
        connect_and_authorize_owner(&transport);

    fill_event_queue(
        &transport, WALLPAPER_BLE_EVENT_DATA_FRAME,
        WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH);
    fake_ble_emit_encryption_change(TEST_CONNECTION_HANDLE, -1);
    fake_ble_emit_disconnect(TEST_CONNECTION_HANDLE);
    wallpaper_ble_event_t failed = take_event(&transport);
    assert(failed.type == WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED);
    assert(failed.connection_handle == owner.connection_handle);
    assert(failed.connection_incarnation == owner.connection_incarnation);
    assert(failed.peer.length == owner.peer.length);
    assert(memcmp(
               failed.peer.bytes, owner.peer.bytes,
               owner.peer.length) == 0);
    assert(!transport.authorized_peer_valid);

    queue_full_auth_fixture_t fixture = {
        .reservation_active = true,
    };
    wallpaper_transfer_service_t service = {
        .wallpaper_open = true,
        .staging_live = true,
        .transfer_id = UINT32_C(0x12345678),
        .negotiated_protocol_version = WALLPAPER_PROTOCOL_VERSION_V2,
        .owner_identity_length = owner.peer.length,
        .storage = {
            .abort = queue_full_storage_abort,
            .ctx = &fixture,
        },
    };
    memcpy(
        service.owner_identity, owner.peer.bytes,
        owner.peer.length);
    const wallpaper_io_auth_loss_port_t auth_loss = {
        .transfer = &service,
        .publish_aborted = queue_full_publish_aborted,
        .release_transfer_owner = queue_full_release_owner,
        .refresh_storage_info = queue_full_refresh_storage_info,
        .ctx = &fixture,
    };
    assert(wallpaper_io_auth_loss_apply(
        &auth_loss, failed.peer.bytes, failed.peer.length));
    assert(!wallpaper_io_auth_loss_apply(
        &auth_loss, failed.peer.bytes, failed.peer.length));
    assert(fixture.abort_calls == 1U);
    assert(fixture.publish_calls == 1U);
    assert(fixture.release_calls == 1U);
    assert(fixture.refresh_calls == 1U);
    assert(!fixture.reservation_active);
    assert(!wallpaper_ble_transport_revoke_authorized_event(
        &transport, &failed));

    size_t terminal_events = 1U;
    while (wallpaper_ble_transport_take_event(
               &transport, TEST_SESSION_EPOCH, &failed)) {
        if (failed.type == WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED) {
            terminal_events++;
        }
    }
    assert(terminal_events == 1U);
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);

    fake_ble_reset();
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));
    fake_ble_set_connection(
        TEST_CONNECTION_HANDLE, 1U, k_other_address, false);
    fake_ble_emit_connect(TEST_CONNECTION_HANDLE);
    wallpaper_ble_event_t event = take_event(&transport);
    assert(event.type == WALLPAPER_BLE_EVENT_CONNECTED);
    fill_event_queue(
        &transport, WALLPAPER_BLE_EVENT_DATA_FRAME,
        WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH);
    fake_ble_emit_encryption_change(TEST_CONNECTION_HANDLE, -1);
    event = take_event(&transport);
    assert(event.type == WALLPAPER_BLE_EVENT_DATA_FRAME);
    assert(!transport.authorized_peer_valid);
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void assert_authentication_failure_preempts_queue(size_t count)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));
    const wallpaper_ble_event_t owner =
        connect_and_authorize_owner(&transport);
    fill_event_queue(
        &transport, WALLPAPER_BLE_EVENT_DATA_FRAME, count);

    fake_ble_emit_encryption_change(TEST_CONNECTION_HANDLE, -1);
    wallpaper_ble_event_t event = take_event(&transport);
    assert(event.type == WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED);
    assert(event.connection_incarnation == owner.connection_incarnation);
    event = take_event(&transport);
    assert(event.type == WALLPAPER_BLE_EVENT_DATA_FRAME);
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_authentication_failure_is_terminal_first(void)
{
    assert_authentication_failure_preempts_queue(1U);
    assert_authentication_failure_preempts_queue(7U);
}

static void test_current_authentication_failure_replaces_stale_terminal(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));
    const wallpaper_ble_event_t owner =
        connect_and_authorize_owner(&transport);
    transport.pending_authentication_failure_stamp =
        (wallpaper_ble_stamp_t){
            .session_epoch = TEST_SESSION_EPOCH,
            .connection_incarnation = UINT64_C(999),
            .transport_generation = owner.transport_generation - 1U,
            .connection_handle = UINT16_C(99),
        };
    transport.pending_authentication_failure_peer.length = 1U;
    transport.pending_authentication_failure_peer.bytes[0] = UINT8_C(0xee);
    transport.authentication_failure_pending = true;
    fill_event_queue(
        &transport, WALLPAPER_BLE_EVENT_DATA_FRAME,
        WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH);

    fake_ble_emit_encryption_change(TEST_CONNECTION_HANDLE, -1);
    const wallpaper_ble_event_t failed = take_event(&transport);
    assert(failed.type == WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED);
    assert(failed.transport_generation == owner.transport_generation);
    assert(failed.connection_incarnation == owner.connection_incarnation);
    assert(failed.peer.length == owner.peer.length);
    assert(memcmp(
               failed.peer.bytes, owner.peer.bytes,
               owner.peer.length) == 0);
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_authentication_failure_never_uses_frame_queue(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));
    const wallpaper_ble_event_t owner =
        connect_and_authorize_owner(&transport);
    fake_ble_fail_next_queue_send(
        restart_session_during_queue_send, &transport);

    fake_ble_emit_encryption_change(TEST_CONNECTION_HANDLE, -1);
    assert(fake_ble_queue_send_failure_hook_calls() == 0U);
    const wallpaper_ble_event_t failed = take_event(&transport);
    assert(failed.type == WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED);
    assert(failed.transport_generation == owner.transport_generation);
    assert(failed.connection_incarnation == owner.connection_incarnation);
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_duplicate_authentication_failure_is_coalesced(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));
    (void)connect_and_authorize_owner(&transport);

    fake_ble_emit_encryption_change(TEST_CONNECTION_HANDLE, -1);
    fake_ble_emit_encryption_change(TEST_CONNECTION_HANDLE, -1);
    wallpaper_ble_event_t event = take_event(&transport);
    assert(event.type == WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED);
    assert(!wallpaper_ble_transport_take_event(
        &transport, TEST_SESSION_EPOCH, &event));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

int main(void)
{
    test_storage_info_transport_behavior();
    test_status_storage_and_rebind_cccds_are_independent();
    test_suffix07_exact_request_precedes_owner_gate();
    test_authentication_failure_is_identity_scoped();
    test_authentication_failure_survives_full_callback_queue();
    test_authentication_failure_is_terminal_first();
    test_current_authentication_failure_replaces_stale_terminal();
    test_authentication_failure_never_uses_frame_queue();
    test_duplicate_authentication_failure_is_coalesced();
    puts("WALLPAPER_BLE_TRANSPORT_TESTS_OK storage_info=read+cccd+notify cccds=03+06+07-independent rebind07=exact28+pre-owner auth_loss=terminal-first+owner-scoped+queue-full fences=owner+security+generation");
    return 0;
}
