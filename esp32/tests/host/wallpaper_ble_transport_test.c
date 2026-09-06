#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "fake_ble_runtime.h"
#include "wallpaper_ble_transport.h"
#include "wallpaper_io_auth_loss.h"

#define TEST_CONNECTION_HANDLE 7U
#define TEST_SESSION_EPOCH UINT64_C(41)

int wallpaper_ble_gap_event_callback(
    struct ble_gap_event *event, void *arg);

static const uint8_t k_owner_address[6] = {1U, 2U, 3U, 4U, 5U, 6U};
static const uint8_t k_other_address[6] = {9U, 8U, 7U, 6U, 5U, 4U};

typedef struct {
    unsigned abort_calls;
    unsigned publish_calls;
    unsigned release_calls;
    unsigned refresh_calls;
    bool reservation_active;
} queue_full_auth_fixture_t;

typedef struct {
    atomic_bool entered;
    atomic_bool release;
} advertising_start_barrier_t;

typedef struct {
    wallpaper_ble_transport_t *transport;
    wallpaper_ble_advertising_result_t result;
} advertising_start_thread_t;

typedef struct {
    wallpaper_ble_transport_t *transport;
    bool stop_requested;
} connect_stop_hook_t;

typedef struct {
    uint32_t old_callback_token;
    bool called;
} orphan_during_start_hook_t;

typedef struct {
    uint16_t connection_handle;
} connect_thread_t;

typedef struct {
    uint32_t callback_token;
    uint16_t connection_handle;
    bool advertising_resumed_inside_terminate;
} terminate_disconnect_hook_t;

static void block_advertising_start(void *ctx)
{
    advertising_start_barrier_t *barrier = ctx;
    atomic_store_explicit(
        &barrier->entered, true, memory_order_release);
    while (!atomic_load_explicit(
               &barrier->release, memory_order_acquire)) {
    }
}

static void wait_for_advertising_start_barrier(
    advertising_start_barrier_t *barrier)
{
    while (!atomic_load_explicit(
               &barrier->entered, memory_order_acquire)) {
    }
}

static void *run_advertising_start(void *ctx)
{
    advertising_start_thread_t *start = ctx;
    start->result = wallpaper_ble_transport_start_advertising(
        start->transport, false, 0U, TEST_SESSION_EPOCH);
    return NULL;
}

static void *run_fake_connect(void *ctx)
{
    const connect_thread_t *connect = ctx;
    fake_ble_emit_connect(connect->connection_handle);
    return NULL;
}

static void stop_after_atomic_connect_entry(void *ctx)
{
    connect_stop_hook_t *hook = ctx;
    hook->stop_requested = wallpaper_ble_transport_begin_stop(
        hook->transport, TEST_SESSION_EPOCH);
}

static uint32_t advertising_callback_token(
    const wallpaper_ble_transport_t *transport)
{
    for (size_t index = 0U;
         index < WALLPAPER_BLE_CALLBACK_CONTEXT_COUNT; ++index) {
        const wallpaper_ble_callback_context_t *context =
            &transport->callback_contexts[index];
        if (context->in_use && context->connection_incarnation == 0U) {
            return context->callback_token;
        }
    }
    assert(false);
    return 0U;
}

static void emit_raw_connect(uint32_t callback_token, uint16_t handle)
{
    struct ble_gap_event event = {
        .type = BLE_GAP_EVENT_CONNECT,
        .connect = {.status = 0, .conn_handle = handle},
    };
    (void)wallpaper_ble_gap_event_callback(
        &event, (void *)(uintptr_t)callback_token);
}

static void emit_raw_disconnect(uint32_t callback_token, uint16_t handle)
{
    struct ble_gap_event event = {
        .type = BLE_GAP_EVENT_DISCONNECT,
        .disconnect = {.conn = {.conn_handle = handle}},
    };
    (void)wallpaper_ble_gap_event_callback(
        &event, (void *)(uintptr_t)callback_token);
}

static void disconnect_during_terminate_hook(void *ctx)
{
    terminate_disconnect_hook_t *hook = ctx;
    emit_raw_disconnect(
        hook->callback_token, hook->connection_handle);
    hook->advertising_resumed_inside_terminate =
        fake_ble_advertising_active();
}

static void inject_old_connect_during_new_start(void *ctx)
{
    orphan_during_start_hook_t *hook = ctx;
    hook->called = true;
    emit_raw_connect(
        hook->old_callback_token, TEST_CONNECTION_HANDLE);
}

static void latch_auth_loss_after_queue_receive(void *ctx)
{
    (void)ctx;
    fake_ble_set_connection(
        TEST_CONNECTION_HANDLE, 1U, k_owner_address, false);
    fake_ble_emit_encryption_change(TEST_CONNECTION_HANDLE, -1);
}

static bool queue_full_storage_abort(void *ctx)
{
    queue_full_auth_fixture_t *fixture = ctx;
    fixture->abort_calls++;
    fixture->reservation_active = false;
    return true;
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
    const size_t phy_requests_before = fake_ble_phy_request_calls();
    fake_ble_set_connection(
        TEST_CONNECTION_HANDLE, 1U, k_owner_address, true);
    fake_ble_emit_connect(TEST_CONNECTION_HANDLE);
    assert(fake_ble_phy_request_calls() == phy_requests_before + 1U);
    wallpaper_ble_event_t event = take_event(transport);
    assert(event.type == WALLPAPER_BLE_EVENT_CONNECTED);
    fake_ble_emit_encryption_change(TEST_CONNECTION_HANDLE, 0);
    event = take_event(transport);
    assert(event.type == WALLPAPER_BLE_EVENT_SECURED);
    assert(event.security.encrypted);
    assert(event.security.authenticated);
    assert(event.security.bonded);
    assert(event.security.secure_connections);
    assert(wallpaper_ble_transport_authorize_connection(
        transport, event.connection_handle,
        event.connection_incarnation, event.peer, true));
    return event;
}

static wallpaper_rebind_candidate_t candidate_from_ble_event(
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

typedef struct {
    wallpaper_ble_transport_t *transport;
    wallpaper_rebind_candidate_t candidate;
    bool observed;
} pending_request_queue_hook_t;

typedef struct {
    const fake_ble_registered_characteristic_t *rebind;
    struct ble_gatt_access_ctxt *write;
    int result;
    bool called;
} refill_rebind_queue_hook_t;

static void observe_pending_request_before_queue_send_returns(void *ctx)
{
    pending_request_queue_hook_t *hook = ctx;
    hook->observed = wallpaper_ble_transport_rebind_request_pending(
        hook->transport, &hook->candidate);
}

static void observe_forced_queue_failure(void *ctx)
{
    bool *called = ctx;
    *called = true;
}

static void refill_rebind_queue_after_receive(void *ctx)
{
    refill_rebind_queue_hook_t *hook = ctx;
    hook->result = hook->rebind->access_cb(
        TEST_CONNECTION_HANDLE, hook->rebind->value_handle,
        hook->write, hook->rebind->arg);
    hook->called = true;
}

static void test_terminate_enotconn_synthesizes_exact_disconnect_once(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));
    const wallpaper_ble_event_t secured =
        connect_and_authorize_owner(&transport);
    const wallpaper_rebind_candidate_t candidate =
        candidate_from_ble_event(&secured);

    /* conn_find succeeds, then the host deletes the connection and defers
     * its real callback before terminate observes ENOTCONN. */
    fake_ble_set_time_us(INT64_C(29999000));
    fake_ble_disconnect_before_next_terminate();
    assert(wallpaper_ble_transport_disconnect_candidate(
        &transport, &candidate));
    assert(fake_ble_pending_disconnect());

    wallpaper_ble_event_t disconnected = take_event(&transport);
    assert(disconnected.type == WALLPAPER_BLE_EVENT_DISCONNECTED);
    assert(disconnected.session_epoch == candidate.session_epoch);
    assert(disconnected.transport_generation ==
           candidate.transport_generation);
    assert(disconnected.connection_incarnation ==
           candidate.connection_incarnation);
    assert(disconnected.connection_handle ==
           candidate.connection_handle);
    assert(disconnected.event_time_ms == UINT64_C(29999));
    assert(wallpaper_ble_transport_event_is_current(
        &transport, &disconnected));
    assert(wallpaper_ble_transport_acknowledge_disconnect_recovery(
        &transport, &candidate));
    assert(wallpaper_ble_transport_disconnect_recovery_released(
        &transport, &candidate));
    assert(wallpaper_ble_transport_advertising_status(&transport) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);

    fake_ble_emit_pending_disconnect();
    assert(!fake_ble_pending_disconnect());
    assert(!wallpaper_ble_transport_take_event(
        &transport, TEST_SESSION_EPOCH, &disconnected));

    assert(wallpaper_ble_transport_begin_stop(
        &transport, TEST_SESSION_EPOCH));
    wallpaper_rebind_candidate_t replacement = {0};
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_reentrant_disconnect_callback_and_enotconn_claim_once(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));
    const wallpaper_ble_event_t secured =
        connect_and_authorize_owner(&transport);
    const wallpaper_rebind_candidate_t candidate =
        candidate_from_ble_event(&secured);

    /*
     * The real callback completes re-entrantly inside terminate, which then
     * still reports ENOTCONN to the synthetic producer.  Both reach the
     * shared completion function; only the exact first claim may enqueue.
     */
    fake_ble_set_time_us(INT64_C(30000000));
    fake_ble_disconnect_during_next_terminate();
    assert(wallpaper_ble_transport_disconnect_candidate(
        &transport, &candidate));
    assert(!fake_ble_pending_disconnect());

    wallpaper_ble_event_t disconnected = take_event(&transport);
    assert(disconnected.type == WALLPAPER_BLE_EVENT_DISCONNECTED);
    assert(disconnected.event_time_ms == UINT64_C(30000));
    assert(disconnected.session_epoch == candidate.session_epoch);
    assert(disconnected.transport_generation ==
           candidate.transport_generation);
    assert(disconnected.connection_incarnation ==
           candidate.connection_incarnation);
    assert(disconnected.connection_handle ==
           candidate.connection_handle);
    assert(!wallpaper_ble_transport_take_event(
        &transport, TEST_SESSION_EPOCH, &disconnected));

    assert(wallpaper_ble_transport_acknowledge_disconnect_recovery(
        &transport, &candidate));
    assert(wallpaper_ble_transport_disconnect_recovery_released(
        &transport, &candidate));
    assert(wallpaper_ble_transport_begin_stop(
        &transport, TEST_SESSION_EPOCH));
    wallpaper_rebind_candidate_t replacement = {0};
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

typedef struct {
    wallpaper_ble_transport_t *transport;
    wallpaper_rebind_candidate_t candidate;
    bool synthetic_completed;
} post_ack_contender_hook_t;

static void complete_and_ack_synthetic_disconnect(void *ctx)
{
    post_ack_contender_hook_t *hook = ctx;
    assert(wallpaper_ble_transport_disconnect_candidate(
        hook->transport, &hook->candidate));
    wallpaper_ble_event_t disconnected = take_event(hook->transport);
    assert(disconnected.type == WALLPAPER_BLE_EVENT_DISCONNECTED);
    assert(disconnected.connection_incarnation ==
           hook->candidate.connection_incarnation);
    assert(wallpaper_ble_transport_acknowledge_disconnect_recovery(
        hook->transport, &hook->candidate));
    hook->synthetic_completed = true;
}

static void test_post_ack_late_disconnect_producer_is_tombstoned(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));
    const wallpaper_ble_event_t secured =
        connect_and_authorize_owner(&transport);
    const wallpaper_rebind_candidate_t candidate =
        candidate_from_ble_event(&secured);

    /* The real callback has entered and stamped A.  While it is paused at
     * the completion clock read, the ENOTCONN producer owns, delivers and
     * acknowledges A.  The resumed callback must not reclaim recovery. */
    post_ack_contender_hook_t hook = {
        .transport = &transport,
        .candidate = candidate,
    };
    fake_ble_disconnect_before_next_terminate();
    fake_ble_hook_next_time_read(
        complete_and_ack_synthetic_disconnect, &hook);
    fake_ble_emit_disconnect(TEST_CONNECTION_HANDLE);
    assert(hook.synthetic_completed);

    wallpaper_ble_event_t unexpected = {0};
    assert(!wallpaper_ble_transport_take_event(
        &transport, TEST_SESSION_EPOCH, &unexpected));
    assert(wallpaper_ble_transport_disconnect_recovery_released(
        &transport, &candidate));
    assert(wallpaper_ble_transport_begin_stop(
        &transport, TEST_SESSION_EPOCH));
    wallpaper_rebind_candidate_t replacement = {0};
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_late_disconnect_callback_cannot_aba_reused_context(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));
    const wallpaper_ble_event_t secured_a =
        connect_and_authorize_owner(&transport);
    const wallpaper_rebind_candidate_t candidate_a =
        candidate_from_ble_event(&secured_a);

    fake_ble_disconnect_before_next_terminate();
    assert(wallpaper_ble_transport_disconnect_candidate(
        &transport, &candidate_a));
    wallpaper_ble_event_t disconnected = take_event(&transport);
    assert(disconnected.type == WALLPAPER_BLE_EVENT_DISCONNECTED);
    assert(wallpaper_ble_transport_acknowledge_disconnect_recovery(
        &transport, &candidate_a));
    assert(wallpaper_ble_transport_advertising_status(&transport) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);

    /* B deliberately reuses A's controller handle before A's delayed GAP
     * callback arrives.  The callback arg must carry an immutable token;
     * a mutable pool-slot pointer would relabel A as B. */
    fake_ble_set_connection(
        TEST_CONNECTION_HANDLE, 1U, k_other_address, true);
    fake_ble_emit_connect(TEST_CONNECTION_HANDLE);
    const wallpaper_ble_event_t connected_b = take_event(&transport);
    assert(connected_b.type == WALLPAPER_BLE_EVENT_CONNECTED);
    assert(connected_b.connection_incarnation >
           candidate_a.connection_incarnation);

    assert(fake_ble_pending_disconnect());
    fake_ble_emit_pending_disconnect();
    assert(!fake_ble_pending_disconnect());
    wallpaper_ble_event_t unexpected = {0};
    assert(!wallpaper_ble_transport_take_event(
        &transport, TEST_SESSION_EPOCH, &unexpected));
    assert(wallpaper_ble_transport_event_is_current(
        &transport, &connected_b));

    fake_ble_emit_encryption_change(TEST_CONNECTION_HANDLE, 0);
    const wallpaper_ble_event_t secured_b = take_event(&transport);
    assert(secured_b.type == WALLPAPER_BLE_EVENT_SECURED);
    assert(secured_b.connection_incarnation ==
           connected_b.connection_incarnation);
    fake_ble_emit_disconnect(TEST_CONNECTION_HANDLE);
    disconnected = take_event(&transport);
    const wallpaper_rebind_candidate_t candidate_b =
        candidate_from_ble_event(&disconnected);
    assert(wallpaper_ble_transport_acknowledge_disconnect_recovery(
        &transport, &candidate_b));

    assert(wallpaper_ble_transport_begin_stop(
        &transport, TEST_SESSION_EPOCH));
    wallpaper_rebind_candidate_t replacement = {0};
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_failed_disconnect_claim_has_no_owner_side_effects(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));
    const wallpaper_ble_event_t secured =
        connect_and_authorize_owner(&transport);
    const wallpaper_rebind_candidate_t current =
        candidate_from_ble_event(&secured);

    /* Seed an impossible newer exact recovery to exercise the invariant
     * failure branch.  B's completion must fail closed: it may neither
     * clear B's fence/authorization nor enqueue an unacknowledgeable event. */
    wallpaper_rebind_candidate_t contending = current;
    contending.connection_incarnation++;
    contending.connection_handle++;
    transport.disconnect_recovery_candidate = contending;
    assert(wallpaper_ble_disconnect_recovery_hold(
        &transport.disconnect_recovery,
        current.transport_generation));
    assert(wallpaper_ble_disconnect_delivery_begin(
        &transport.disconnect_delivery,
        current.transport_generation));

    fake_ble_emit_disconnect(TEST_CONNECTION_HANDLE);
    wallpaper_ble_event_t unexpected = {0};
    assert(!wallpaper_ble_transport_take_event(
        &transport, TEST_SESSION_EPOCH, &unexpected));
    assert(wallpaper_ble_transport_event_is_current(
        &transport, &secured));

    /* This deliberately corrupted invariant is isolated from normal stop
     * recovery; host shutdown remains the final test cleanup barrier. */
    atomic_store_explicit(
        &transport.active_session_epoch, 0U,
        memory_order_release);
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_runtime_candidate_recheck_requires_live_security(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));
    const wallpaper_ble_event_t secured =
        connect_and_authorize_owner(&transport);
    const wallpaper_rebind_candidate_t candidate =
        candidate_from_ble_event(&secured);
    assert(wallpaper_ble_transport_candidate_is_current(
        &transport, &candidate));

    /* The handle/stamp/identity remain unchanged while the controller's
     * live security state is downgraded between SECURED and commit. */
    fake_ble_set_connection(
        TEST_CONNECTION_HANDLE, 1U, k_owner_address, false);
    assert(!wallpaper_ble_transport_candidate_is_current(
        &transport, &candidate));
    fake_ble_set_connection(
        TEST_CONNECTION_HANDLE, 1U, k_owner_address, true);
    assert(wallpaper_ble_transport_candidate_is_current(
        &transport, &candidate));

    wallpaper_rebind_candidate_t stale = candidate;
    stale.connection_incarnation++;
    assert(wallpaper_ble_transport_deauthorize_candidate(
        &transport, &stale));
    assert(transport.authorized_peer_valid);
    assert(wallpaper_ble_transport_deauthorize_candidate(
        &transport, &candidate));
    assert(!transport.authorized_peer_valid);

    fake_ble_emit_disconnect(TEST_CONNECTION_HANDLE);
    wallpaper_ble_event_t disconnected = take_event(&transport);
    const wallpaper_rebind_candidate_t disconnected_candidate =
        candidate_from_ble_event(&disconnected);
    assert(wallpaper_ble_transport_acknowledge_disconnect_recovery(
        &transport, &disconnected_candidate));
    assert(wallpaper_ble_transport_begin_stop(
        &transport, TEST_SESSION_EPOCH));
    wallpaper_rebind_candidate_t replacement = {0};
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_repeated_idle_start_stop_reclaims_advertising_tokens(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    for (size_t cycle = 0U;
         cycle < WALLPAPER_BLE_CALLBACK_CONTEXT_COUNT + 3U;
         ++cycle) {
        const uint64_t epoch = TEST_SESSION_EPOCH + cycle;
        assert(wallpaper_ble_transport_start_advertising(
            &transport, false, 0U, epoch) ==
               WALLPAPER_BLE_ADVERTISING_ACTIVE);
        assert(wallpaper_ble_transport_begin_stop(
            &transport, epoch));
        wallpaper_rebind_candidate_t replacement = {0};
        assert(wallpaper_ble_transport_disconnect_stop_status(
                   &transport, NULL, &replacement) ==
               WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
        assert(wallpaper_ble_transport_stop_advertising(&transport));
    }
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_stop_waits_for_inflight_physical_start_and_late_connect(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    advertising_start_barrier_t before_publish = {0};
    advertising_start_barrier_t after_publish = {0};
    fake_ble_hook_next_adv_start_before_publish(
        block_advertising_start, &before_publish);
    fake_ble_hook_next_adv_start_after_publish(
        block_advertising_start, &after_publish);
    advertising_start_thread_t start = {.transport = &transport};
    pthread_t start_thread;
    assert(pthread_create(
               &start_thread, NULL, run_advertising_start,
               &start) == 0);
    wait_for_advertising_start_barrier(&before_publish);

    /* STOP wins before the readiness owner publishes the physical start.
     * The exact token and owner claim must remain live, so quiescence cannot
     * seal while a late physical success may still publish a callback. */
    assert(wallpaper_ble_transport_begin_stop(
        &transport, TEST_SESSION_EPOCH));
    wallpaper_rebind_candidate_t replacement = {0};
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_BLOCKED);

    atomic_store_explicit(
        &before_publish.release, true, memory_order_release);
    wait_for_advertising_start_barrier(&after_publish);
    fake_ble_set_connection(
        TEST_CONNECTION_HANDLE, 1U, k_owner_address, true);
    fake_ble_emit_connect(TEST_CONNECTION_HANDLE);
    atomic_store_explicit(
        &after_publish.release, true, memory_order_release);
    assert(pthread_join(start_thread, NULL) == 0);
    assert(start.result == WALLPAPER_BLE_ADVERTISING_DEFERRED);

    const wallpaper_ble_event_t connected = take_event(&transport);
    assert(connected.type == WALLPAPER_BLE_EVENT_CONNECTED);
    const wallpaper_rebind_candidate_t candidate =
        candidate_from_ble_event(&connected);
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_RECONNECT);
    assert(replacement.connection_incarnation ==
           candidate.connection_incarnation);
    assert(wallpaper_ble_transport_disconnect_candidate(
        &transport, &candidate));
    fake_ble_emit_disconnect(TEST_CONNECTION_HANDLE);
    const wallpaper_ble_event_t disconnected = take_event(&transport);
    assert(disconnected.type == WALLPAPER_BLE_EVENT_DISCONNECTED);
    assert(disconnected.connection_incarnation ==
           candidate.connection_incarnation);
    assert(wallpaper_ble_transport_acknowledge_disconnect_for_stop(
        &transport, &candidate));
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, &candidate, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_late_advertising_abort_failure_retries_before_quiescence(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    advertising_start_barrier_t before_publish = {0};
    advertising_start_barrier_t after_publish = {0};
    fake_ble_hook_next_adv_start_before_publish(
        block_advertising_start, &before_publish);
    fake_ble_hook_next_adv_start_after_publish(
        block_advertising_start, &after_publish);
    advertising_start_thread_t start = {.transport = &transport};
    pthread_t start_thread;
    assert(pthread_create(
               &start_thread, NULL, run_advertising_start,
               &start) == 0);
    wait_for_advertising_start_barrier(&before_publish);
    assert(wallpaper_ble_transport_begin_stop(
        &transport, TEST_SESSION_EPOCH));

    atomic_store_explicit(
        &before_publish.release, true, memory_order_release);
    wait_for_advertising_start_barrier(&after_publish);
    assert(fake_ble_advertising_active());
    /* The readiness abort and the first stop poll both see transient HCI
     * failures. Neither may reuse the earlier pre-start ENOTCONN proof. */
    fake_ble_fail_next_adv_stops(-77, 2U);
    atomic_store_explicit(
        &after_publish.release, true, memory_order_release);
    assert(pthread_join(start_thread, NULL) == 0);
    assert(start.result != WALLPAPER_BLE_ADVERTISING_ACTIVE);
    assert(fake_ble_advertising_active());

    wallpaper_rebind_candidate_t replacement = {0};
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_BLOCKED);
    assert(fake_ble_advertising_active());
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(!fake_ble_advertising_active());
    assert(fake_ble_adv_stop_calls() >= 4U);
    assert(wallpaper_ble_transport_stop_advertising(&transport));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_fast_rejected_connect_during_start_claim_requires_cleanup(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    advertising_start_barrier_t after_publish = {0};
    fake_ble_hook_next_adv_start_after_publish(
        block_advertising_start, &after_publish);
    advertising_start_thread_t start = {.transport = &transport};
    pthread_t start_thread;
    assert(pthread_create(
               &start_thread, NULL, run_advertising_start,
               &start) == 0);
    wait_for_advertising_start_barrier(&after_publish);
    assert(fake_ble_advertising_active());

    /* Physical CONNECT consumes advertising while readiness still owns a
     * START_CLAIMED transaction. Descriptor rejection completes immediately,
     * but that proof must remain visible until the start owner leaves. */
    fake_ble_fail_next_terminates(BLE_HS_ENOTCONN, 1U);
    fake_ble_emit_connect(TEST_CONNECTION_HANDLE);
    assert(!fake_ble_advertising_active());
    atomic_store_explicit(
        &after_publish.release, true, memory_order_release);
    assert(pthread_join(start_thread, NULL) == 0);
    assert(start.result ==
           WALLPAPER_BLE_ADVERTISING_CLEANUP_REQUIRED);

    assert(wallpaper_ble_transport_poll(&transport));
    wallpaper_rebind_candidate_t replacement = {0};
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_provisional_connect_barrier_is_not_terminated_by_poll(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
               &transport, false, 0U, TEST_SESSION_EPOCH) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    fake_ble_set_connection(
        TEST_CONNECTION_HANDLE, 1U, k_owner_address, true);

    advertising_start_barrier_t descriptor_barrier = {0};
    fake_ble_hook_next_conn_find_success(
        block_advertising_start, &descriptor_barrier);
    connect_thread_t connect = {
        .connection_handle = TEST_CONNECTION_HANDLE,
    };
    pthread_t connect_thread;
    assert(pthread_create(
               &connect_thread, NULL, run_fake_connect,
               &connect) == 0);
    wait_for_advertising_start_barrier(&descriptor_barrier);

    const size_t terminate_calls_before =
        fake_ble_terminate_calls();
    assert(!wallpaper_ble_transport_poll(&transport));
    const size_t terminate_calls_during_provisional =
        fake_ble_terminate_calls();
    atomic_store_explicit(
        &descriptor_barrier.release, true, memory_order_release);
    assert(pthread_join(connect_thread, NULL) == 0);

    /* The raw barrier protects STOP/final close while the callback validates
     * the descriptor. It is not yet a confirmed rejection and maintenance
     * must not turn it into a terminate request. */
    assert(terminate_calls_during_provisional ==
           terminate_calls_before);
    const wallpaper_ble_event_t connected = take_event(&transport);
    assert(connected.type == WALLPAPER_BLE_EVENT_CONNECTED);
    const wallpaper_rebind_candidate_t candidate =
        candidate_from_ble_event(&connected);
    assert(wallpaper_ble_transport_begin_stop(
        &transport, TEST_SESSION_EPOCH));
    wallpaper_rebind_candidate_t replacement = {0};
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_RECONNECT);
    assert(wallpaper_ble_transport_disconnect_candidate(
        &transport, &candidate));
    fake_ble_emit_disconnect(TEST_CONNECTION_HANDLE);
    const wallpaper_ble_event_t disconnected = take_event(&transport);
    assert(disconnected.type == WALLPAPER_BLE_EVENT_DISCONNECTED);
    assert(wallpaper_ble_transport_acknowledge_disconnect_for_stop(
        &transport, &candidate));
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, &candidate, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_rejected_disconnect_cannot_resume_before_retry_returns(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
               &transport, false, 0U, TEST_SESSION_EPOCH) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    const uint32_t callback_token =
        advertising_callback_token(&transport);

    /* Missing descriptor confirms a raw RUNNING rejection. */
    fake_ble_fail_next_terminates(-77, 1U);
    fake_ble_emit_connect(TEST_CONNECTION_HANDLE);
    assert(!fake_ble_advertising_active());

    terminate_disconnect_hook_t hook = {
        .callback_token = callback_token,
        .connection_handle = TEST_CONNECTION_HANDLE,
    };
    fake_ble_hook_next_terminate(
        disconnect_during_terminate_hook, &hook);
    assert(wallpaper_ble_transport_poll(&transport));

    /* Exact DISCONNECT may race the in-flight retry, but it only records the
     * observation. The retry owner releases the token and resumes advertising
     * after its terminate call returns, so a reused handle cannot be killed. */
    assert(!hook.advertising_resumed_inside_terminate);
    assert(fake_ble_advertising_active());
    assert(wallpaper_ble_transport_begin_stop(
        &transport, TEST_SESSION_EPOCH));
    wallpaper_rebind_candidate_t replacement = {0};
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_rejected_running_connect_terminate_retries_until_exact_disconnect(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
               &transport, false, 0U, TEST_SESSION_EPOCH) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    const uint32_t callback_token =
        advertising_callback_token(&transport);

    /* No descriptor exists, so the physically connected handle is rejected.
     * A transient HCI terminate failure must retain both its callback token
     * and stop-connect ownership until the exact DISCONNECT arrives. */
    fake_ble_fail_next_terminates(-77, 1U);
    fake_ble_emit_connect(TEST_CONNECTION_HANDLE);
    assert(fake_ble_terminate_calls() == 1U);
    fake_ble_fail_next_terminates(BLE_HS_EALREADY, 1U);
    assert(!wallpaper_ble_transport_poll(&transport));

    emit_raw_disconnect(callback_token, TEST_CONNECTION_HANDLE);
    assert(fake_ble_advertising_active());
    assert(wallpaper_ble_transport_begin_stop(
        &transport, TEST_SESSION_EPOCH));
    wallpaper_rebind_candidate_t replacement = {0};
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_rejected_running_connect_maintenance_enotconn_restarts_advertising(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
               &transport, false, 0U, TEST_SESSION_EPOCH) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    fake_ble_fail_next_terminates(-77, 1U);
    fake_ble_emit_connect(TEST_CONNECTION_HANDLE);
    assert(!fake_ble_advertising_active());

    fake_ble_fail_next_terminates(BLE_HS_ENOTCONN, 1U);
    assert(wallpaper_ble_transport_poll(&transport));
    assert(fake_ble_advertising_active());
    assert(wallpaper_ble_transport_begin_stop(
        &transport, TEST_SESSION_EPOCH));
    wallpaper_rebind_candidate_t replacement = {0};
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_rejected_stale_connect_terminate_retries_to_not_connected(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
               &transport, false, 0U, TEST_SESSION_EPOCH) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    const uint32_t callback_token =
        advertising_callback_token(&transport);
    assert(wallpaper_ble_transport_begin_stop(
        &transport, TEST_SESSION_EPOCH));

    /* Physical stop reclaimed the advertising slot.  A callback already in
     * flight still carries its immutable token and must create a raw barrier. */
    fake_ble_fail_next_terminates(-77, 2U);
    emit_raw_connect(callback_token, TEST_CONNECTION_HANDLE);
    wallpaper_rebind_candidate_t replacement = {0};
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_BLOCKED);
    fake_ble_fail_next_terminates(BLE_HS_ENOTCONN, 1U);
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_late_connect_after_quiescent_status_prevents_final_close(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
               &transport, false, 0U, TEST_SESSION_EPOCH) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    const uint32_t callback_token =
        advertising_callback_token(&transport);
    assert(wallpaper_ble_transport_begin_stop(
        &transport, TEST_SESSION_EPOCH));
    wallpaper_rebind_candidate_t replacement = {0};
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);

    /* Status sealed STOP, but final close has not run.  A CONNECT callback
     * that already owns its immutable token must reopen/block that seal. */
    fake_ble_fail_next_terminates(-77, 1U);
    emit_raw_connect(callback_token, TEST_CONNECTION_HANDLE);
    assert(!wallpaper_ble_transport_stop_advertising(&transport));
    assert(wallpaper_ble_transport_start_advertising(
               &transport, false, 0U, TEST_SESSION_EPOCH + 1U) ==
           WALLPAPER_BLE_ADVERTISING_FAILED);
    assert(atomic_load_explicit(
               &transport.active_session_epoch,
               memory_order_acquire) == TEST_SESSION_EPOCH);

    fake_ble_fail_next_terminates(BLE_HS_ENOTCONN, 1U);
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_connect_after_final_close_blocks_next_session_until_cleanup(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
               &transport, false, 0U, TEST_SESSION_EPOCH) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    const uint32_t old_callback_token =
        advertising_callback_token(&transport);
    assert(wallpaper_ble_transport_begin_stop(
        &transport, TEST_SESSION_EPOCH));
    wallpaper_rebind_candidate_t replacement = {0};
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));

    /* A controller event already queued behind final close must still create
     * a durable orphan barrier.  It cannot be mislabeled as a retained start
     * for the next epoch, and host deinit retries it before freeing callbacks. */
    fake_ble_fail_next_terminates(-77, 2U);
    emit_raw_connect(old_callback_token, TEST_CONNECTION_HANDLE);
    assert(wallpaper_ble_transport_start_advertising(
               &transport, false, 0U, TEST_SESSION_EPOCH + 1U) ==
           WALLPAPER_BLE_ADVERTISING_FAILED);
    assert(atomic_load_explicit(
               &transport.active_session_epoch,
               memory_order_acquire) == 0U);
    fake_ble_fail_next_terminates(-77, 1U);
    assert(!wallpaper_ble_transport_poll(&transport));
    fake_ble_fail_next_terminates(BLE_HS_ENOTCONN, 1U);
    assert(wallpaper_ble_transport_poll(&transport));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_connect_after_final_close_is_cleaned_by_idle_maintenance(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
               &transport, false, 0U, TEST_SESSION_EPOCH) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    const uint32_t old_callback_token =
        advertising_callback_token(&transport);
    assert(wallpaper_ble_transport_begin_stop(
        &transport, TEST_SESSION_EPOCH));
    wallpaper_rebind_candidate_t replacement = {0};
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));

    fake_ble_fail_next_terminates(-77, 2U);
    emit_raw_connect(old_callback_token, TEST_CONNECTION_HANDLE);
    assert(!wallpaper_ble_transport_poll(&transport));
    assert(atomic_load_explicit(
               &transport.active_session_epoch,
               memory_order_acquire) == 0U);
    fake_ble_fail_next_terminates(BLE_HS_ENOTCONN, 1U);
    assert(wallpaper_ble_transport_poll(&transport));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_old_connect_after_new_start_resumes_current_advertising(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
               &transport, false, 0U, TEST_SESSION_EPOCH) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    const uint32_t old_callback_token =
        advertising_callback_token(&transport);
    assert(wallpaper_ble_transport_begin_stop(
        &transport, TEST_SESSION_EPOCH));
    wallpaper_rebind_candidate_t replacement = {0};
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));

    const uint64_t next_epoch = TEST_SESSION_EPOCH + 1U;
    assert(wallpaper_ble_transport_start_advertising(
               &transport, false, 0U, next_epoch) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    assert(fake_ble_advertising_active());

    /* The old controller callback arrives after the new START postcheck.
     * Its physical CONNECT ends advertising, but exact cleanup belongs to
     * the live generation and must restart that generation afterward. */
    fake_ble_set_advertising_active(false);
    fake_ble_fail_next_terminates(-77, 1U);
    emit_raw_connect(old_callback_token, TEST_CONNECTION_HANDLE);
    fake_ble_fail_next_terminates(BLE_HS_ENOTCONN, 1U);
    assert(wallpaper_ble_transport_poll(&transport));
    assert(fake_ble_advertising_active());

    assert(wallpaper_ble_transport_begin_stop(
        &transport, next_epoch));
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_provisional_raw_entry_rebinds_to_current_generation(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
               &transport, false, 0U, TEST_SESSION_EPOCH) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    const uint32_t old_callback_token =
        advertising_callback_token(&transport);
    const uint32_t old_generation =
        wallpaper_ble_transport_generation(&transport);
    assert(wallpaper_ble_transport_begin_stop(
        &transport, TEST_SESSION_EPOCH));
    wallpaper_rebind_candidate_t replacement = {0};
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));

    const uint64_t next_epoch = TEST_SESSION_EPOCH + 1U;
    assert(wallpaper_ble_transport_start_advertising(
               &transport, false, 0U, next_epoch) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    const uint32_t current_generation =
        wallpaper_ble_transport_generation(&transport);
    assert(current_generation != old_generation);

    /* Models the callback loading G1 just before START advances to G2, then
     * acquiring the raw registry lock after G2 is active. Confirmation of
     * this still-provisional token must bind cleanup/resume to G2. */
    transport.rejected_connections[0] =
        (wallpaper_ble_rejected_connection_t){
            .connection_handle = TEST_CONNECTION_HANDLE,
            .callback_token = old_callback_token,
            .transport_generation = old_generation,
            .valid = true,
        };
    fake_ble_set_advertising_active(false);
    fake_ble_fail_next_terminates(-77, 1U);
    emit_raw_connect(old_callback_token, TEST_CONNECTION_HANDLE);
    fake_ble_fail_next_terminates(BLE_HS_ENOTCONN, 1U);
    assert(wallpaper_ble_transport_poll(&transport));
    assert(fake_ble_advertising_active());

    assert(wallpaper_ble_transport_begin_stop(
        &transport, next_epoch));
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_old_connect_racing_new_start_enters_cleanup_only_epoch(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
               &transport, false, 0U, TEST_SESSION_EPOCH) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    const uint32_t old_callback_token =
        advertising_callback_token(&transport);
    assert(wallpaper_ble_transport_begin_stop(
        &transport, TEST_SESSION_EPOCH));
    wallpaper_rebind_candidate_t replacement = {0};
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));

    orphan_during_start_hook_t hook = {
        .old_callback_token = old_callback_token,
    };
    fake_ble_fail_next_terminates(-77, 2U);
    fake_ble_hook_next_adv_start_after_publish(
        inject_old_connect_during_new_start, &hook);
    const uint64_t cleanup_epoch = TEST_SESSION_EPOCH + 1U;
    assert(wallpaper_ble_transport_start_advertising(
               &transport, false, 0U, cleanup_epoch) ==
           WALLPAPER_BLE_ADVERTISING_CLEANUP_REQUIRED);
    assert(hook.called);
    assert(atomic_load_explicit(
               &transport.active_session_epoch,
               memory_order_acquire) == cleanup_epoch);
    assert(!wallpaper_ble_transport_poll(&transport));
    fake_ble_fail_next_terminates(BLE_HS_ENOTCONN, 1U);
    assert(wallpaper_ble_transport_poll(&transport));
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_candidate_disconnect_transient_failure_is_exactly_retryable(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));
    const wallpaper_ble_event_t secured =
        connect_and_authorize_owner(&transport);
    const wallpaper_rebind_candidate_t candidate =
        candidate_from_ble_event(&secured);

    fake_ble_fail_next_terminates(-77, 1U);
    assert(!wallpaper_ble_transport_disconnect_candidate(
        &transport, &candidate));
    assert(wallpaper_ble_transport_candidate_is_live(
        &transport, &candidate));
    assert(wallpaper_ble_transport_disconnect_candidate(
        &transport, &candidate));
    fake_ble_emit_disconnect(TEST_CONNECTION_HANDLE);
    const wallpaper_ble_event_t disconnected = take_event(&transport);
    assert(disconnected.type == WALLPAPER_BLE_EVENT_DISCONNECTED);
    assert(disconnected.connection_incarnation ==
           candidate.connection_incarnation);
    assert(wallpaper_ble_transport_acknowledge_disconnect_recovery(
        &transport, &candidate));
    assert(wallpaper_ble_transport_begin_stop(
        &transport, TEST_SESSION_EPOCH));
    wallpaper_rebind_candidate_t replacement = {0};
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_stop_reclaim_cannot_split_connect_entry_from_token_mark(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
               &transport, false, 0U, TEST_SESSION_EPOCH) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    connect_stop_hook_t hook = {.transport = &transport};
    fake_ble_hook_next_conn_find_success(
        stop_after_atomic_connect_entry, &hook);
    fake_ble_set_connection(
        TEST_CONNECTION_HANDLE, 1U, k_owner_address, true);
    fake_ble_emit_connect(TEST_CONNECTION_HANDLE);
    assert(hook.stop_requested);

    const wallpaper_ble_event_t connected = take_event(&transport);
    assert(connected.type == WALLPAPER_BLE_EVENT_CONNECTED);
    const wallpaper_rebind_candidate_t candidate =
        candidate_from_ble_event(&connected);
    wallpaper_rebind_candidate_t replacement = {0};
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_RECONNECT);
    assert(replacement.connection_incarnation ==
           candidate.connection_incarnation);
    assert(wallpaper_ble_transport_disconnect_candidate(
        &transport, &candidate));
    fake_ble_emit_disconnect(TEST_CONNECTION_HANDLE);
    const wallpaper_ble_event_t disconnected = take_event(&transport);
    assert(disconnected.type == WALLPAPER_BLE_EVENT_DISCONNECTED);
    assert(wallpaper_ble_transport_acknowledge_disconnect_for_stop(
        &transport, &candidate));
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, &candidate, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_auth_loss_enotconn_synthesizes_exact_disconnect_once(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));
    const wallpaper_ble_event_t secured =
        connect_and_authorize_owner(&transport);
    const wallpaper_rebind_candidate_t candidate =
        candidate_from_ble_event(&secured);
    fake_ble_emit_encryption_change(TEST_CONNECTION_HANDLE, -1);
    wallpaper_ble_event_t failed = take_event(&transport);
    assert(failed.type == WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED);

    fake_ble_disconnect_before_next_terminate();
    assert(wallpaper_ble_transport_revoke_authorized_event(
        &transport, &failed));
    assert(fake_ble_pending_disconnect());
    wallpaper_ble_event_t disconnected = take_event(&transport);
    assert(disconnected.type == WALLPAPER_BLE_EVENT_DISCONNECTED);
    assert(disconnected.session_epoch == candidate.session_epoch);
    assert(disconnected.transport_generation ==
           candidate.transport_generation);
    assert(disconnected.connection_incarnation ==
           candidate.connection_incarnation);
    assert(disconnected.connection_handle ==
           candidate.connection_handle);
    assert(wallpaper_ble_transport_acknowledge_disconnect_for_stop(
        &transport, &candidate));

    fake_ble_emit_pending_disconnect();
    assert(!wallpaper_ble_transport_take_event(
        &transport, TEST_SESSION_EPOCH, &disconnected));
    assert(wallpaper_ble_transport_begin_stop(
        &transport, TEST_SESSION_EPOCH));
    wallpaper_rebind_candidate_t replacement = {0};
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, &candidate, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_auth_loss_transient_terminate_failure_requires_exact_retry(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));
    const wallpaper_ble_event_t secured =
        connect_and_authorize_owner(&transport);
    const wallpaper_rebind_candidate_t candidate =
        candidate_from_ble_event(&secured);
    fake_ble_emit_encryption_change(TEST_CONNECTION_HANDLE, -1);
    wallpaper_ble_event_t failed = take_event(&transport);
    assert(failed.type == WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED);

    fake_ble_fail_next_terminates(-77, 1U);
    assert(!wallpaper_ble_transport_revoke_authorized_event(
        &transport, &failed));
    assert(!transport.authorized_peer_valid);
    assert(wallpaper_ble_transport_candidate_is_live(
        &transport, &candidate));
    assert(wallpaper_ble_transport_disconnect_candidate(
        &transport, &candidate));
    fake_ble_emit_disconnect(TEST_CONNECTION_HANDLE);
    const wallpaper_ble_event_t disconnected = take_event(&transport);
    assert(disconnected.type == WALLPAPER_BLE_EVENT_DISCONNECTED);
    assert(disconnected.connection_incarnation ==
           candidate.connection_incarnation);
    assert(wallpaper_ble_transport_acknowledge_disconnect_recovery(
        &transport, &candidate));
    assert(wallpaper_ble_transport_begin_stop(
        &transport, TEST_SESSION_EPOCH));
    wallpaper_rebind_candidate_t replacement = {0};
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_generic_disconnect_enotconn_synthesizes_exact_disconnect_once(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));
    const wallpaper_ble_event_t secured =
        connect_and_authorize_owner(&transport);
    const wallpaper_rebind_candidate_t candidate =
        candidate_from_ble_event(&secured);

    fake_ble_disconnect_before_next_terminate();
    wallpaper_ble_transport_disconnect(&transport);
    wallpaper_ble_event_t disconnected = take_event(&transport);
    assert(disconnected.type == WALLPAPER_BLE_EVENT_DISCONNECTED);
    assert(disconnected.session_epoch == candidate.session_epoch);
    assert(disconnected.transport_generation ==
           candidate.transport_generation);
    assert(disconnected.connection_incarnation ==
           candidate.connection_incarnation);
    assert(disconnected.connection_handle ==
           candidate.connection_handle);
    assert(wallpaper_ble_transport_acknowledge_disconnect_recovery(
        &transport, &candidate));
    fake_ble_emit_pending_disconnect();
    assert(!wallpaper_ble_transport_take_event(
        &transport, TEST_SESSION_EPOCH, &disconnected));
    assert(wallpaper_ble_transport_begin_stop(
        &transport, TEST_SESSION_EPOCH));
    wallpaper_rebind_candidate_t replacement = {0};
    assert(wallpaper_ble_transport_disconnect_stop_status(
               &transport, NULL, &replacement) ==
           WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT);
    assert(wallpaper_ble_transport_stop_advertising(&transport));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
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

static void test_pending_suffix07_request_survives_terminal_first_auth_loss(void)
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
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));
    const fake_ble_registered_characteristic_t *control =
        fake_ble_registered_characteristic(1U);
    const fake_ble_registered_characteristic_t *rebind =
        fake_ble_registered_characteristic(7U);
    assert(control != NULL && rebind != NULL);

    fake_ble_set_connection(
        TEST_CONNECTION_HANDLE, 1U, k_owner_address, false);
    fake_ble_emit_connect(TEST_CONNECTION_HANDLE);
    const wallpaper_ble_event_t connected = take_event(&transport);
    assert(connected.type == WALLPAPER_BLE_EVENT_CONNECTED);
    assert(wallpaper_ble_transport_authorize_connection(
        &transport, connected.connection_handle,
        connected.connection_incarnation, connected.peer, true));
    fake_ble_emit_subscribe(
        TEST_CONNECTION_HANDLE, rebind->value_handle, true);

    struct os_mbuf input = {.length = sizeof(request)};
    memcpy(input.bytes, request, sizeof(request));
    struct ble_gatt_access_ctxt write = {
        .op = BLE_GATT_ACCESS_OP_WRITE_CHR,
        .om = &input,
    };
    const wallpaper_rebind_candidate_t candidate =
        candidate_from_ble_event(&connected);
    pending_request_queue_hook_t queue_hook = {
        .transport = &transport,
        .candidate = candidate,
    };
    fake_ble_hook_next_queue_send_success(
        observe_pending_request_before_queue_send_returns,
        &queue_hook);
    assert(rebind->access_cb(
               TEST_CONNECTION_HANDLE, rebind->value_handle,
               &write, rebind->arg) == 0);
    assert(fake_ble_queue_send_success_hook_calls() == 1U);
    assert(queue_hook.observed);
    assert(rebind->access_cb(
               TEST_CONNECTION_HANDLE, rebind->value_handle,
               &write, rebind->arg) == 0);

    /* Even when auth loss latches after the initial terminal check and while
     * the consumer is receiving suffix-07, failure stays terminal-first and
     * the exact request is deferred rather than lost. */
    fake_ble_hook_next_queue_receive_success(
        latch_auth_loss_after_queue_receive, NULL);
    const wallpaper_ble_event_t failed = take_event(&transport);
    assert(failed.type == WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED);
    assert(wallpaper_ble_transport_rebind_request_pending(
        &transport, &candidate));
    assert(!wallpaper_ble_transport_authorize_connection(
        &transport, connected.connection_handle,
        connected.connection_incarnation, connected.peer, false));
    assert(control->access_cb(
               TEST_CONNECTION_HANDLE, control->value_handle,
               &write, control->arg) ==
           BLE_ATT_ERR_INSUFFICIENT_AUTHEN);

    const wallpaper_ble_event_t frame = take_event(&transport);
    assert(frame.type == WALLPAPER_BLE_EVENT_REBIND_FRAME);
    assert(wallpaper_ble_transport_rebind_request_pending(
        &transport, &candidate));
    const wallpaper_ble_event_t second_frame = take_event(&transport);
    assert(second_frame.type == WALLPAPER_BLE_EVENT_REBIND_FRAME);
    assert(!wallpaper_ble_transport_rebind_request_pending(
        &transport, &candidate));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_failed_suffix07_enqueue_rolls_back_pending_marker(void)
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
    assert(wallpaper_ble_transport_start_advertising(
               &transport, false, 0U, TEST_SESSION_EPOCH) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    const fake_ble_registered_characteristic_t *rebind =
        fake_ble_registered_characteristic(7U);
    assert(rebind != NULL);
    fake_ble_set_connection(
        TEST_CONNECTION_HANDLE, 1U, k_owner_address, false);
    fake_ble_emit_connect(TEST_CONNECTION_HANDLE);
    const wallpaper_ble_event_t connected = take_event(&transport);
    const wallpaper_rebind_candidate_t candidate =
        candidate_from_ble_event(&connected);
    fake_ble_emit_subscribe(
        TEST_CONNECTION_HANDLE, rebind->value_handle, true);

    struct os_mbuf input = {.length = sizeof(request)};
    memcpy(input.bytes, request, sizeof(request));
    struct ble_gatt_access_ctxt write = {
        .op = BLE_GATT_ACCESS_OP_WRITE_CHR,
        .om = &input,
    };
    bool failure_hook_called = false;
    fake_ble_fail_next_queue_send(
        observe_forced_queue_failure, &failure_hook_called);
    assert(rebind->access_cb(
               TEST_CONNECTION_HANDLE, rebind->value_handle,
               &write, rebind->arg) ==
           BLE_ATT_ERR_INSUFFICIENT_RES);
    assert(failure_hook_called);
    assert(fake_ble_queue_send_failure_hook_calls() == 1U);
    assert(!wallpaper_ble_transport_rebind_request_pending(
        &transport, &candidate));
    wallpaper_ble_event_t overflow = take_event(&transport);
    assert(overflow.type == WALLPAPER_BLE_EVENT_BUSY);
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_pending_suffix07_count_includes_dequeued_inflight_frame(void)
{
    static const uint8_t valid_request[WALLPAPER_REBIND_REQUEST_BYTES] = {
        0x45U, 0x45U, 0x50U, 0x52U, 0x01U, 0x01U, 0x10U, 0x00U,
        0x01U, 0x02U, 0x03U, 0x04U, 0x05U, 0x06U, 0x07U, 0x08U,
        0x09U, 0x0aU, 0x0bU, 0x0cU, 0x0dU, 0x0eU, 0x0fU, 0x10U,
        0xdeU, 0x82U, 0x72U, 0xb2U,
    };
    uint8_t malformed[WALLPAPER_REBIND_REQUEST_BYTES] = {0};
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
               &transport, false, 0U, TEST_SESSION_EPOCH) ==
           WALLPAPER_BLE_ADVERTISING_ACTIVE);
    const fake_ble_registered_characteristic_t *rebind =
        fake_ble_registered_characteristic(7U);
    assert(rebind != NULL);
    fake_ble_set_connection(
        TEST_CONNECTION_HANDLE, 1U, k_owner_address, false);
    fake_ble_emit_connect(TEST_CONNECTION_HANDLE);
    const wallpaper_ble_event_t connected = take_event(&transport);
    const wallpaper_rebind_candidate_t candidate =
        candidate_from_ble_event(&connected);
    assert(wallpaper_ble_transport_authorize_connection(
        &transport, connected.connection_handle,
        connected.connection_incarnation, connected.peer, true));
    fake_ble_emit_subscribe(
        TEST_CONNECTION_HANDLE, rebind->value_handle, true);

    struct os_mbuf input = {.length = sizeof(malformed)};
    memcpy(input.bytes, malformed, sizeof(malformed));
    struct ble_gatt_access_ctxt write = {
        .op = BLE_GATT_ACCESS_OP_WRITE_CHR,
        .om = &input,
    };
    for (size_t index = 0U;
         index < WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH; ++index) {
        assert(rebind->access_cb(
                   TEST_CONNECTION_HANDLE, rebind->value_handle,
                   &write, rebind->arg) == 0);
    }
    memcpy(input.bytes, valid_request, sizeof(valid_request));
    refill_rebind_queue_hook_t refill = {
        .rebind = rebind,
        .write = &write,
        .result = -1,
    };
    fake_ble_hook_next_queue_receive_success(
        refill_rebind_queue_after_receive, &refill);
    wallpaper_ble_event_t frame = take_event(&transport);
    assert(frame.type == WALLPAPER_BLE_EVENT_REBIND_FRAME);
    assert(refill.called);
    assert(refill.result == 0);

    for (size_t index = 1U;
         index < WALLPAPER_BLE_CALLBACK_QUEUE_DEPTH; ++index) {
        frame = take_event(&transport);
        assert(frame.type == WALLPAPER_BLE_EVENT_REBIND_FRAME);
    }
    /* Eight malformed frames have been consumed; the valid ninth frame is
     * still queued and must remain visible to terminal-first auth loss. */
    assert(wallpaper_ble_transport_rebind_request_pending(
        &transport, &candidate));
    fake_ble_emit_encryption_change(TEST_CONNECTION_HANDLE, -1);
    const wallpaper_ble_event_t failed = take_event(&transport);
    assert(failed.type == WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED);
    assert(wallpaper_ble_transport_rebind_request_pending(
        &transport, &candidate));
    frame = take_event(&transport);
    assert(frame.type == WALLPAPER_BLE_EVENT_REBIND_FRAME);
    assert(memcmp(
               frame.frame, valid_request,
               sizeof(valid_request)) == 0);
    assert(!wallpaper_ble_transport_rebind_request_pending(
        &transport, &candidate));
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

static void test_latched_auth_loss_closes_queued_legacy_authority(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));
    const wallpaper_ble_event_t owner =
        connect_and_authorize_owner(&transport);

    /* Queue a successful security snapshot and an authorized legacy command
     * before the host reports authentication loss. */
    fake_ble_emit_encryption_change(TEST_CONNECTION_HANDLE, 0);
    wallpaper_ble_event_t legacy = owner;
    legacy.type = WALLPAPER_BLE_EVENT_CONTROL_FRAME;
    assert(xQueueSend(transport.event_queue, &legacy, 0U) == pdTRUE);
    assert(wallpaper_ble_transport_event_is_authorized(
        &transport, &legacy));

    fake_ble_set_connection(
        TEST_CONNECTION_HANDLE, 1U, k_owner_address, false);
    fake_ble_emit_encryption_change(TEST_CONNECTION_HANDLE, -1);
    const wallpaper_ble_event_t failed = take_event(&transport);
    assert(failed.type == WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED);

    /* The terminal latch itself closes the consumer authority.  The worker
     * may not execute already-queued legacy frames in the gap before its
     * exact revoke/terminate cleanup runs. */
    assert(!wallpaper_ble_transport_event_is_authorized(
        &transport, &legacy));
    assert(wallpaper_ble_transport_revoke_authorized_event(
        &transport, &failed));

    const wallpaper_rebind_candidate_t candidate =
        candidate_from_ble_event(&owner);
    assert(!wallpaper_ble_transport_candidate_is_current(
        &transport, &candidate));
    wallpaper_ble_event_t stale = {0};
    assert(!wallpaper_ble_transport_take_event(
        &transport, TEST_SESSION_EPOCH, &stale));

    /* Exact same-connection rebind may authorize the new security
     * generation, while the failed generation remains tombstoned. */
    fake_ble_set_connection(
        TEST_CONNECTION_HANDLE, 1U, k_owner_address, true);
    assert(wallpaper_ble_transport_authorize_connection(
        &transport, owner.connection_handle,
        owner.connection_incarnation, owner.peer, true));
    assert(!wallpaper_ble_transport_event_is_authorized(
        &transport, &legacy));
    wallpaper_ble_event_t new_legacy = legacy;
    new_legacy.authorization_generation = atomic_load_explicit(
        &transport.authorization_generation, memory_order_acquire);
    assert(wallpaper_ble_transport_event_is_authorized(
        &transport, &new_legacy));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

static void test_auth_loss_between_latch_check_and_receive_is_terminal_first(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));
    (void)connect_and_authorize_owner(&transport);
    const fake_ble_registered_characteristic_t *control =
        fake_ble_registered_characteristic(1U);
    assert(control != NULL);
    struct os_mbuf input = {.length = 1U, .bytes = {0U}};
    struct ble_gatt_access_ctxt write = {
        .op = BLE_GATT_ACCESS_OP_WRITE_CHR,
        .om = &input,
    };
    assert(control->access_cb(
               TEST_CONNECTION_HANDLE, control->value_handle,
               &write, control->arg) == 0);

    fake_ble_hook_next_queue_receive_success(
        latch_auth_loss_after_queue_receive, NULL);
    const wallpaper_ble_event_t failed = take_event(&transport);
    assert(failed.type == WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED);
    assert(wallpaper_ble_transport_revoke_authorized_event(
        &transport, &failed));
    wallpaper_ble_event_t stale = {0};
    assert(!wallpaper_ble_transport_take_event(
        &transport, TEST_SESSION_EPOCH, &stale));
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
    fake_ble_set_time_us(INT64_C(29999000));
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
    size_t disconnect_events = 0U;
    while (wallpaper_ble_transport_take_event(
               &transport, TEST_SESSION_EPOCH, &failed)) {
        if (failed.type == WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED) {
            terminal_events++;
        } else if (failed.type == WALLPAPER_BLE_EVENT_DISCONNECTED) {
            disconnect_events++;
            assert(failed.event_time_ms == UINT64_C(29999));
        }
    }
    assert(terminal_events == 1U);
    assert(disconnect_events == 1U);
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

static void test_duplicate_authentication_failure_after_take_before_revoke_is_coalesced(void)
{
    fake_ble_reset();
    wallpaper_ble_transport_t transport;
    assert(wallpaper_ble_transport_init(&transport) == ESP_OK);
    assert(wallpaper_ble_transport_start_advertising(
        &transport, false, 0U, TEST_SESSION_EPOCH));
    (void)connect_and_authorize_owner(&transport);

    fake_ble_emit_encryption_change(TEST_CONNECTION_HANDLE, -1);
    wallpaper_ble_event_t failed = take_event(&transport);
    assert(failed.type == WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED);
    const uint32_t failed_generation = failed.authorization_generation;

    /* The terminal has left the latch, but its exact revoke is not complete. */
    fake_ble_emit_encryption_change(TEST_CONNECTION_HANDLE, -1);
    assert(wallpaper_ble_transport_revoke_authorized_event(
        &transport, &failed));
    assert(atomic_load_explicit(
               &transport.authorization_generation,
               memory_order_acquire) == failed_generation);
    assert(!wallpaper_ble_transport_take_event(
        &transport, TEST_SESSION_EPOCH, &failed));
    assert(wallpaper_ble_transport_deinit(&transport) == ESP_OK);
}

int main(void)
{
    test_storage_info_transport_behavior();
    test_status_storage_and_rebind_cccds_are_independent();
    test_suffix07_exact_request_precedes_owner_gate();
    test_pending_suffix07_request_survives_terminal_first_auth_loss();
    test_failed_suffix07_enqueue_rolls_back_pending_marker();
    test_pending_suffix07_count_includes_dequeued_inflight_frame();
    test_terminate_enotconn_synthesizes_exact_disconnect_once();
    test_reentrant_disconnect_callback_and_enotconn_claim_once();
    test_post_ack_late_disconnect_producer_is_tombstoned();
    test_late_disconnect_callback_cannot_aba_reused_context();
    test_failed_disconnect_claim_has_no_owner_side_effects();
    test_runtime_candidate_recheck_requires_live_security();
    test_repeated_idle_start_stop_reclaims_advertising_tokens();
    test_stop_waits_for_inflight_physical_start_and_late_connect();
    test_late_advertising_abort_failure_retries_before_quiescence();
    test_fast_rejected_connect_during_start_claim_requires_cleanup();
    test_provisional_connect_barrier_is_not_terminated_by_poll();
    test_rejected_disconnect_cannot_resume_before_retry_returns();
    test_rejected_running_connect_terminate_retries_until_exact_disconnect();
    test_rejected_running_connect_maintenance_enotconn_restarts_advertising();
    test_rejected_stale_connect_terminate_retries_to_not_connected();
    test_late_connect_after_quiescent_status_prevents_final_close();
    test_connect_after_final_close_blocks_next_session_until_cleanup();
    test_connect_after_final_close_is_cleaned_by_idle_maintenance();
    test_old_connect_after_new_start_resumes_current_advertising();
    test_provisional_raw_entry_rebinds_to_current_generation();
    test_old_connect_racing_new_start_enters_cleanup_only_epoch();
    test_candidate_disconnect_transient_failure_is_exactly_retryable();
    test_stop_reclaim_cannot_split_connect_entry_from_token_mark();
    test_auth_loss_enotconn_synthesizes_exact_disconnect_once();
    test_auth_loss_transient_terminate_failure_requires_exact_retry();
    test_generic_disconnect_enotconn_synthesizes_exact_disconnect_once();
    test_authentication_failure_is_identity_scoped();
    test_latched_auth_loss_closes_queued_legacy_authority();
    test_auth_loss_between_latch_check_and_receive_is_terminal_first();
    test_authentication_failure_survives_full_callback_queue();
    test_authentication_failure_is_terminal_first();
    test_current_authentication_failure_replaces_stale_terminal();
    test_authentication_failure_never_uses_frame_queue();
    test_duplicate_authentication_failure_is_coalesced();
    test_duplicate_authentication_failure_after_take_before_revoke_is_coalesced();
    puts("WALLPAPER_BLE_TRANSPORT_TESTS_OK storage_info=read+cccd+notify cccds=03+06+07-independent rebind07=exact28+pre-owner auth_loss=terminal-first+owner-scoped+queue-full fences=owner+security+generation");
    return 0;
}
