#define main wallpaper_rebind_service_suite_not_run
#include "wallpaper_rebind_service_test.c"
#undef main

#include "wallpaper_transfer_service.h"
#include "wallpaper_ble_transport_readiness.h"
#include "../../components/wallpaper_animation/include/eebadge/wallpaper_animation.h"
#include "../../components/app/providers/storage/wallpaper/wallpaper_manifest.h"

#define WALLPAPER_IO_WORKER_HOST_TEST 1
#define WALLPAPER_IO_REBIND_WORKER_HOST_TEST 1
#include "../../components/app/services/wallpaper/wallpaper_io_worker.c"
#undef WALLPAPER_IO_REBIND_WORKER_HOST_TEST
#undef WALLPAPER_IO_WORKER_HOST_TEST

#define WORKER_EVENTS_MAX 32U
#define WORKER_TRANSPORT_QUEUE_DEPTH 8U

typedef struct {
    int results[3];
    size_t count;
} worker_deinit_fake_t;

typedef struct {
    size_t calls;
    bool succeeds;
} outer_idle_publish_fake_t;

typedef struct {
    size_t calls;
    size_t before_advertising_calls;
    size_t invalidate_on_call;
    bool current;
    bool invalidate_before_advertising;
} command_current_fake_t;

static bool fake_command_is_current(void *ctx)
{
    command_current_fake_t *fake = ctx;
    ++fake->calls;
    if (fake->invalidate_on_call == fake->calls) {
        fake->current = false;
    }
    return fake->current;
}

static void fake_before_advertising(void *ctx)
{
    command_current_fake_t *fake = ctx;
    ++fake->before_advertising_calls;
    if (fake->invalidate_before_advertising) {
        fake->current = false;
    }
}

static bool fake_outer_idle_publish(void *ctx)
{
    outer_idle_publish_fake_t *fake = ctx;
    ++fake->calls;
    return fake->succeeds;
}

static int fake_worker_transport_deinit(void *ctx)
{
    worker_deinit_fake_t *fake = ctx;
    return fake->results[fake->count++];
}

static void test_worker_transport_cleanup_retries_across_ticks(void)
{
    bool transport_initialized = true;
    bool start_cleanup_pending = false;
    worker_deinit_fake_t fake = {
        .results = {-5, -6, 0},
    };

    int result = wallpaper_io_transport_cleanup_retry(
        &transport_initialized, fake_worker_transport_deinit, &fake);
    start_cleanup_pending = result != 0;
    assert(result == -5);
    assert(transport_initialized);
    assert(start_cleanup_pending);
    assert(fake.count == 1U);

    result = wallpaper_io_transport_cleanup_retry(
        &transport_initialized, fake_worker_transport_deinit, &fake);
    start_cleanup_pending = result != 0;
    assert(result == -6);
    assert(transport_initialized);
    assert(start_cleanup_pending);
    assert(fake.count == 2U);

    result = wallpaper_io_transport_cleanup_retry(
        &transport_initialized, fake_worker_transport_deinit, &fake);
    start_cleanup_pending = result != 0;
    assert(result == 0);
    assert(!transport_initialized);
    assert(!start_cleanup_pending);
    assert(fake.count == 3U);

    assert(wallpaper_io_transport_cleanup_retry(
               &transport_initialized,
               fake_worker_transport_deinit, &fake) == 0);
    assert(fake.count == 3U);
}

static void test_shutdown_exit_waits_for_transport_maintenance(void)
{
    assert(!wallpaper_io_worker_shutdown_can_exit(
        true, false, false));
    assert(!wallpaper_io_worker_shutdown_can_exit(
        false, false, true));
    assert(!wallpaper_io_worker_shutdown_can_exit(
        true, true, true));
    assert(wallpaper_io_worker_shutdown_can_exit(
        true, false, true));
}

typedef struct {
    wallpaper_io_rebind_event_t fifo[WORKER_TRANSPORT_QUEUE_DEPTH];
    size_t head;
    size_t count;
    wallpaper_io_rebind_event_t pending_disconnect;
    bool pending_disconnect_valid;
    bool pending_disconnect_delivered;
    bool overflow;
} worker_transport_queue_fake_t;

static bool worker_transport_queue_send(
    worker_transport_queue_fake_t *queue,
    const wallpaper_io_rebind_event_t *event)
{
    if (queue->count == WORKER_TRANSPORT_QUEUE_DEPTH) {
        queue->overflow = true;
        return false;
    }
    const size_t tail =
        (queue->head + queue->count) % WORKER_TRANSPORT_QUEUE_DEPTH;
    queue->fifo[tail] = *event;
    ++queue->count;
    return true;
}

static void worker_transport_queue_hold_disconnect(
    worker_transport_queue_fake_t *queue,
    const wallpaper_io_rebind_event_t *event)
{
    queue->pending_disconnect = *event;
    queue->pending_disconnect_valid = true;
    queue->pending_disconnect_delivered = false;
    if (worker_transport_queue_send(queue, event)) {
        queue->pending_disconnect_delivered = true;
    }
}

static bool worker_transport_queue_take(
    worker_transport_queue_fake_t *queue,
    wallpaper_io_rebind_event_t *event)
{
    if (queue->count != 0U) {
        *event = queue->fifo[queue->head];
        queue->head =
            (queue->head + 1U) % WORKER_TRANSPORT_QUEUE_DEPTH;
        --queue->count;
        return true;
    }
    if (queue->pending_disconnect_valid &&
        !queue->pending_disconnect_delivered) {
        *event = queue->pending_disconnect;
        queue->pending_disconnect_delivered = true;
        return true;
    }
    if (queue->overflow) {
        memset(event, 0, sizeof(*event));
        event->type = WALLPAPER_IO_REBIND_EVENT_BUSY;
        queue->overflow = false;
        return true;
    }
    return false;
}

typedef struct {
    fixture_t *service_fixture;
    wallpaper_ble_advertising_result_t start_result;
    wallpaper_ble_advertising_result_t advertising_status;
    wallpaper_rebind_candidate_t current_candidate;
    wallpaper_rebind_candidate_t published_candidates[WORKER_EVENTS_MAX];
    wallpaper_rebind_status_t published_statuses[WORKER_EVENTS_MAX];
    wallpaper_rebind_candidate_t disconnected_candidates[WORKER_EVENTS_MAX];
    wallpaper_rebind_candidate_t acknowledged_candidates[WORKER_EVENTS_MAX];
    wallpaper_rebind_candidate_t stop_acknowledged_candidates[
        WORKER_EVENTS_MAX];
    wallpaper_rebind_candidate_t released_candidates[WORKER_EVENTS_MAX];
    wallpaper_rebind_candidate_t stop_status_candidates[WORKER_EVENTS_MAX];
    bool stop_status_candidate_valid[WORKER_EVENTS_MAX];
    wallpaper_rebind_status_t ui_statuses[WORKER_EVENTS_MAX];
    wallpaper_io_rebind_ui_state_t ui_rebind_states[WORKER_EVENTS_MAX];
    uint64_t ui_outer_epochs[WORKER_EVENTS_MAX];
    char ui_passkeys[WORKER_EVENTS_MAX][7];
    uint32_t random_values[8];
    size_t random_count;
    size_t random_index;
    size_t publish_count;
    size_t disconnect_count;
    size_t acknowledge_count;
    size_t stop_acknowledge_count;
    size_t release_query_count;
    size_t stop_status_query_count;
    size_t ui_count;
    unsigned start_calls;
    unsigned begin_stop_calls;
    unsigned stop_calls;
    unsigned authorize_calls;
    unsigned deauthorize_calls;
    unsigned initiate_security_calls;
    unsigned repeat_ready_calls;
    unsigned clear_candidate_calls;
    uint64_t start_epoch;
    bool start_pairing_enabled;
    uint32_t start_passkey;
    bool publish_succeeds;
    bool disconnect_succeeds;
    bool acknowledge_succeeds;
    bool stop_acknowledge_succeeds;
    bool begin_stop_succeeds;
    bool stop_succeeds;
    bool recovery_released;
    wallpaper_io_rebind_stop_status_t stop_status;
    wallpaper_rebind_candidate_t stop_replacement_candidate;
    bool repeat_ready_succeeds;
    bool candidate_current;
    bool rebind_request_pending;
    bool require_stop_ack_for_quiescent;
    bool held_candidate_valid;
    wallpaper_rebind_candidate_t held_candidate;
    bool replace_current_on_publish;
    wallpaper_rebind_candidate_t replacement_candidate;
    const uint64_t *observed_outer_epoch;
} worker_fake_t;

static uint32_t request_crc32(const uint8_t *bytes, size_t length)
{
    uint32_t crc = UINT32_MAX;
    for (size_t offset = 0U; offset < length; ++offset) {
        crc ^= bytes[offset];
        for (unsigned bit = 0U; bit < 8U; ++bit) {
            const uint32_t mask = (uint32_t)-(int32_t)(crc & 1U);
            crc = (crc >> 1) ^ (UINT32_C(0xedb88320) & mask);
        }
    }
    return ~crc;
}

static void write_u32(uint8_t *bytes, uint32_t value)
{
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
    bytes[2] = (uint8_t)(value >> 16);
    bytes[3] = (uint8_t)(value >> 24);
}

static void make_request_frame(
    uint8_t frame[WALLPAPER_REBIND_REQUEST_BYTES],
    wallpaper_rebind_opcode_t opcode, const uint8_t nonce[16])
{
    memset(frame, 0, WALLPAPER_REBIND_REQUEST_BYTES);
    memcpy(frame, "EEPR", 4U);
    frame[4] = 1U;
    frame[5] = (uint8_t)opcode;
    frame[6] = 16U;
    memcpy(&frame[8], nonce, 16U);
    write_u32(&frame[24], request_crc32(frame, 24U));
}

static void decode_worker_frame(
    wallpaper_io_rebind_event_t *event, const uint8_t *frame,
    size_t frame_length)
{
    memset(&event->request, 0, sizeof(event->request));
    memset(event->malformed_nonce, 0, sizeof(event->malformed_nonce));
    event->frame_error = wallpaper_rebind_decode_request(
        frame, frame_length, &event->request);
    if (frame_length == WALLPAPER_REBIND_REQUEST_BYTES) {
        memcpy(
            event->malformed_nonce, &frame[8],
            sizeof(event->malformed_nonce));
    }
}

static wallpaper_ble_advertising_result_t fake_start_advertising(
    void *ctx, bool pairing_enabled, uint32_t passkey,
    uint64_t session_epoch)
{
    worker_fake_t *fake = ctx;
    ++fake->start_calls;
    fake->start_epoch = session_epoch;
    fake->start_pairing_enabled = pairing_enabled;
    fake->start_passkey = passkey;
    assert(fake->service_fixture->fake.operation_calls[
               OP_RECONCILE_BONDS] != 0U);
    return fake->start_result;
}

static wallpaper_ble_advertising_result_t fake_advertising_status(void *ctx)
{
    return ((worker_fake_t *)ctx)->advertising_status;
}

static bool fake_stop_advertising(void *ctx)
{
    worker_fake_t *fake = ctx;
    ++fake->stop_calls;
    return fake->stop_succeeds;
}

static void fake_authorize_connection(
    void *ctx, const wallpaper_rebind_candidate_t *candidate,
    bool authorized)
{
    worker_fake_t *fake = ctx;
    assert(candidate != NULL);
    if (authorized) {
        ++fake->authorize_calls;
    } else {
        ++fake->deauthorize_calls;
    }
}

static bool fake_initiate_security(
    void *ctx, const wallpaper_rebind_candidate_t *candidate)
{
    worker_fake_t *fake = ctx;
    ++fake->initiate_security_calls;
    assert(candidates_equal(candidate, &fake->current_candidate));
    return true;
}

static bool fake_mark_repeat_pairing_ready(
    void *ctx, const wallpaper_rebind_candidate_t *candidate)
{
    worker_fake_t *fake = ctx;
    ++fake->repeat_ready_calls;
    assert(candidate != NULL);
    assert(fake->service_fixture->fake.operation_calls[OP_DELETE_OLD] == 1U);
    return fake->repeat_ready_succeeds;
}

static bool fake_publish_rebind_status(
    void *ctx, const wallpaper_rebind_candidate_t *candidate,
    const uint8_t bytes[WALLPAPER_REBIND_STATUS_BYTES])
{
    worker_fake_t *fake = ctx;
    assert(candidate != NULL);
    assert(fake->publish_count < WORKER_EVENTS_MAX);
    wallpaper_rebind_status_t status = {
        .state = (wallpaper_rebind_state_t)bytes[5],
        .error = (wallpaper_rebind_error_t)(
            (uint16_t)bytes[24] | ((uint16_t)bytes[25] << 8)),
        .remaining_seconds = (uint16_t)(
            (uint16_t)bytes[26] | ((uint16_t)bytes[27] << 8)),
    };
    memcpy(status.nonce, &bytes[8], sizeof(status.nonce));
    fake->published_candidates[fake->publish_count] = *candidate;
    fake->published_statuses[fake->publish_count] = status;
    ++fake->publish_count;
    if (fake->replace_current_on_publish) {
        fake->current_candidate = fake->replacement_candidate;
        fake->replace_current_on_publish = false;
    }
    return fake->publish_succeeds;
}

static bool fake_disconnect_candidate(
    void *ctx, const wallpaper_rebind_candidate_t *candidate)
{
    worker_fake_t *fake = ctx;
    assert(candidate != NULL);
    assert(fake->disconnect_count < WORKER_EVENTS_MAX);
    fake->disconnected_candidates[fake->disconnect_count++] = *candidate;
    return fake->disconnect_succeeds;
}

static bool fake_begin_stop(void *ctx, uint64_t session_epoch)
{
    worker_fake_t *fake = ctx;
    assert(session_epoch != 0U);
    ++fake->begin_stop_calls;
    return fake->begin_stop_succeeds;
}

static bool fake_acknowledge_disconnect(
    void *ctx, const wallpaper_rebind_candidate_t *candidate)
{
    worker_fake_t *fake = ctx;
    assert(candidate != NULL);
    assert(fake->acknowledge_count < WORKER_EVENTS_MAX);
    fake->acknowledged_candidates[fake->acknowledge_count++] = *candidate;
    return fake->acknowledge_succeeds;
}

static bool fake_acknowledge_disconnect_for_stop(
    void *ctx, const wallpaper_rebind_candidate_t *candidate)
{
    worker_fake_t *fake = ctx;
    assert(candidate != NULL);
    assert(fake->stop_acknowledge_count < WORKER_EVENTS_MAX);
    fake->stop_acknowledged_candidates[
        fake->stop_acknowledge_count++] = *candidate;
    return fake->stop_acknowledge_succeeds;
}

static bool fake_disconnect_recovery_released(
    void *ctx, const wallpaper_rebind_candidate_t *candidate)
{
    worker_fake_t *fake = ctx;
    assert(candidate != NULL);
    assert(fake->release_query_count < WORKER_EVENTS_MAX);
    fake->released_candidates[fake->release_query_count++] = *candidate;
    return fake->recovery_released;
}

static wallpaper_io_rebind_stop_status_t fake_disconnect_stop_status(
    void *ctx, const wallpaper_rebind_candidate_t *candidate,
    wallpaper_rebind_candidate_t *replacement)
{
    worker_fake_t *fake = ctx;
    assert(replacement != NULL);
    assert(fake->stop_status_query_count < WORKER_EVENTS_MAX);
    const size_t index = fake->stop_status_query_count++;
    fake->stop_status_candidate_valid[index] = candidate != NULL;
    if (candidate != NULL) {
        fake->stop_status_candidates[index] = *candidate;
    }
    if (fake->stop_status == WALLPAPER_IO_REBIND_STOP_RECONNECT) {
        *replacement = fake->stop_replacement_candidate;
    }
    if (fake->require_stop_ack_for_quiescent &&
        fake->stop_acknowledge_count == 0U) {
        return WALLPAPER_IO_REBIND_STOP_BLOCKED;
    }
    return fake->stop_status;
}

static void fake_clear_candidate(void *ctx)
{
    ++((worker_fake_t *)ctx)->clear_candidate_calls;
}

static uint32_t fake_random32(void *ctx)
{
    worker_fake_t *fake = ctx;
    assert(fake->random_index < fake->random_count);
    return fake->random_values[fake->random_index++];
}

static bool fake_candidate_is_active_current(
    void *ctx, const wallpaper_rebind_candidate_t *candidate)
{
    worker_fake_t *fake = ctx;
    return fake->candidate_current &&
           candidates_equal(candidate, &fake->current_candidate);
}

static bool fake_rebind_request_pending(
    void *ctx, const wallpaper_rebind_candidate_t *candidate)
{
    worker_fake_t *fake = ctx;
    return fake->rebind_request_pending &&
           candidates_equal(candidate, &fake->current_candidate);
}

static bool fake_candidate_ui_is_eligible(
    void *ctx, const wallpaper_rebind_candidate_t *candidate)
{
    worker_fake_t *fake = ctx;
    if (fake_candidate_is_active_current(ctx, candidate)) {
        return true;
    }
    return fake->held_candidate_valid && !fake->candidate_current &&
           candidates_equal(candidate, &fake->held_candidate);
}

static void fake_publish_ui(
    void *ctx, const wallpaper_rebind_status_t *status,
    const char passkey[7], wallpaper_io_rebind_ui_state_t rebind_state)
{
    worker_fake_t *fake = ctx;
    assert(status != NULL);
    assert(fake->ui_count < WORKER_EVENTS_MAX);
    fake->ui_statuses[fake->ui_count] = *status;
    fake->ui_rebind_states[fake->ui_count] = rebind_state;
    fake->ui_outer_epochs[fake->ui_count] =
        fake->observed_outer_epoch == NULL
            ? 0U
            : *fake->observed_outer_epoch;
    if (passkey != NULL) {
        memcpy(fake->ui_passkeys[fake->ui_count], passkey, 7U);
    }
    ++fake->ui_count;
}

static wallpaper_io_rebind_worker_ports_t worker_ports(worker_fake_t *fake)
{
    return (wallpaper_io_rebind_worker_ports_t){
        .start_advertising = fake_start_advertising,
        .advertising_status = fake_advertising_status,
        .stop_advertising = fake_stop_advertising,
        .authorize_connection = fake_authorize_connection,
        .initiate_security = fake_initiate_security,
        .mark_repeat_pairing_ready = fake_mark_repeat_pairing_ready,
        .publish_rebind_status = fake_publish_rebind_status,
        .disconnect_candidate = fake_disconnect_candidate,
        .begin_stop = fake_begin_stop,
        .acknowledge_disconnect = fake_acknowledge_disconnect,
        .acknowledge_disconnect_for_stop =
            fake_acknowledge_disconnect_for_stop,
        .disconnect_recovery_released =
            fake_disconnect_recovery_released,
        .disconnect_stop_status = fake_disconnect_stop_status,
        .clear_candidate = fake_clear_candidate,
        .random32 = fake_random32,
        .candidate_is_current = fake_candidate_is_active_current,
        .rebind_request_pending = fake_rebind_request_pending,
        .candidate_ui_is_eligible = fake_candidate_ui_is_eligible,
        .publish_ui = fake_publish_ui,
        .ctx = fake,
    };
}

static void initialize_worker_fixture(
    fixture_t *service_fixture, worker_fake_t *fake,
    wallpaper_io_rebind_worker_t *worker, bool with_owner,
    const wallpaper_rebind_candidate_t *candidate)
{
    fixture_init(service_fixture, with_owner, candidate);
    memset(fake, 0, sizeof(*fake));
    fake->service_fixture = service_fixture;
    fake->start_result = WALLPAPER_BLE_ADVERTISING_ACTIVE;
    fake->advertising_status = WALLPAPER_BLE_ADVERTISING_ACTIVE;
    fake->current_candidate = *candidate;
    fake->publish_succeeds = true;
    fake->disconnect_succeeds = true;
    fake->acknowledge_succeeds = true;
    fake->stop_acknowledge_succeeds = true;
    fake->begin_stop_succeeds = true;
    fake->stop_succeeds = true;
    fake->stop_status = WALLPAPER_IO_REBIND_STOP_BLOCKED;
    fake->repeat_ready_succeeds = true;
    fake->candidate_current = true;
    const wallpaper_io_rebind_worker_ports_t ports = worker_ports(fake);
    assert(wallpaper_io_rebind_worker_init(
        worker, &service_fixture->service, &service_fixture->owners,
        &ports));
}

static wallpaper_io_rebind_event_t worker_event(
    wallpaper_io_rebind_event_type_t type,
    const wallpaper_rebind_candidate_t *candidate)
{
    wallpaper_io_rebind_event_t event = {
        .type = type,
        .candidate = *candidate,
    };
    return event;
}

static void arm_worker(
    wallpaper_io_rebind_worker_t *worker, worker_fake_t *fake,
    const wallpaper_rebind_candidate_t *candidate, uint64_t now_ms)
{
    const size_t ui_before = fake->ui_count;
    const size_t publish_before = fake->publish_count;
    wallpaper_io_rebind_event_t event = worker_event(
        WALLPAPER_IO_REBIND_EVENT_FRAME, candidate);
    uint8_t frame[WALLPAPER_REBIND_REQUEST_BYTES];
    make_request_frame(frame, WALLPAPER_REBIND_OPCODE_REQUEST,
                       REQUEST.nonce);
    decode_worker_frame(&event, frame, sizeof(frame));
    fake->random_values[0] = 0U;
    fake->random_values[1] = UINT32_C(1000007);
    fake->random_count = 2U;
    wallpaper_io_rebind_worker_handle_event(worker, &event, true, now_ms);
    assert(fake->random_index == 2U);
    assert(fake->publish_count == publish_before + 1U);
    assert(fake->published_statuses[publish_before].state ==
           WALLPAPER_REBIND_STATE_ARMED);
    assert(fake->ui_count == ui_before + 1U);
    assert(fake->ui_rebind_states[ui_before] ==
           WALLPAPER_IO_REBIND_UI_ARMED);
    assert(fake->ui_statuses[ui_before].remaining_seconds == 30U);
    assert(strcmp(fake->ui_passkeys[ui_before], "000007") == 0);
}

static void test_existing_owner_allows_idle_rebind_but_transfer_is_busy(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, true, &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 11U));
    wallpaper_io_rebind_event_t connected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_CONNECTED, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &connected, true, 100U);

    wallpaper_io_rebind_event_t request = worker_event(
        WALLPAPER_IO_REBIND_EVENT_FRAME, &DISTINCT_CANDIDATE);
    uint8_t frame[WALLPAPER_REBIND_REQUEST_BYTES];
    make_request_frame(frame, WALLPAPER_REBIND_OPCODE_REQUEST,
                       REQUEST.nonce);
    decode_worker_frame(&request, frame, sizeof(frame));
    request.admission_busy = true;
    const size_t publish_before = fake.publish_count;
    wallpaper_io_rebind_worker_handle_event(
        &worker, &request, true, 1000U);
    assert(fake.publish_count == publish_before + 1U);
    assert(fake.published_statuses[publish_before].state ==
           WALLPAPER_REBIND_STATE_BUSY);
    assert(fake.published_statuses[publish_before].error ==
           WALLPAPER_REBIND_ERROR_BUSY);
    assert(memcmp(fake.published_statuses[publish_before].nonce,
                  REQUEST.nonce, WALLPAPER_REBIND_NONCE_BYTES) == 0);
    assert(!service_fixture.service.session.active);
    assert(fake.random_index == 0U);

    request.admission_busy = false;
    fake.random_values[0] = 0U;
    fake.random_values[1] = UINT32_C(1000007);
    fake.random_count = 2U;
    wallpaper_io_rebind_worker_handle_event(
        &worker, &request, true, 1001U);
    assert(service_fixture.service.session.active);
    assert(fake.published_statuses[publish_before + 1U].state ==
           WALLPAPER_REBIND_STATE_ARMED);
    assert(fake.ui_rebind_states[fake.ui_count - 1U] ==
           WALLPAPER_IO_REBIND_UI_ARMED);
}

static void test_local_cancel_publishes_terminal_and_disconnects_candidate(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, true, &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 12U));
    wallpaper_io_rebind_event_t connected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_CONNECTED, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &connected, true, 100U);
    arm_worker(&worker, &fake, &DISTINCT_CANDIDATE, 1000U);
    const size_t publish_before = fake.publish_count;
    const size_t ui_before = fake.ui_count;
    const size_t disconnect_before = fake.disconnect_count;

    wallpaper_io_rebind_worker_cancel_active(&worker);

    assert(!service_fixture.service.session.active);
    assert(fake.publish_count == publish_before + 1U);
    assert(fake.published_statuses[publish_before].state ==
           WALLPAPER_REBIND_STATE_CANCELED);
    assert(fake.ui_count == ui_before + 1U);
    assert(fake.ui_rebind_states[ui_before] ==
           WALLPAPER_IO_REBIND_UI_TERMINAL);
    assert(fake.disconnect_count == disconnect_before + 1U);
}

static void test_boot_precedes_value_only_advertising_and_deferred_is_accepted(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false, &DISTINCT_CANDIDATE);
    fake.start_result = WALLPAPER_BLE_ADVERTISING_DEFERRED;
    fake.advertising_status = WALLPAPER_BLE_ADVERTISING_DEFERRED;

    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 11U));
    assert(worker.transport_session_owned);
    assert(fake.start_calls == 1U);
    assert(!fake.start_pairing_enabled);
    assert(fake.start_passkey == 0U);
    assert(fake.start_epoch == 11U);
    assert(fake.random_index == 0U);
    assert(fake.ui_count == 1U);
    assert(fake.ui_statuses[0].state == WALLPAPER_REBIND_STATE_IDLE);
    assert(fake.ui_rebind_states[0] == WALLPAPER_IO_REBIND_UI_IDLE);
    assert(fake.ui_passkeys[0][0] == '\0');
    assert(worker.advertising_requested);
    assert(!wallpaper_io_rebind_worker_teardown_complete(&worker));
    assert(!wallpaper_io_rebind_worker_radio_start(&worker, 12U));
    assert(fake.start_calls == 1U);
    assert(worker.active_session_epoch == 11U);

    wallpaper_io_rebind_worker_poll(&worker, 100U);
    assert(fake.stop_calls == 0U);
    /* A partial rollback reports FAILED status but retains stop ownership. */
    fake.advertising_status = WALLPAPER_BLE_ADVERTISING_FAILED;
    fake.begin_stop_succeeds = false;
    wallpaper_io_rebind_worker_poll(&worker, 110U);
    assert(worker.teardown_requested);
    assert(fake.begin_stop_calls == 1U);
    assert(fake.stop_calls == 0U);
    assert(worker.transport_session_owned);
    assert(fake.ui_statuses[fake.ui_count - 1U].state ==
           WALLPAPER_REBIND_STATE_ERROR);
    assert(fake.ui_statuses[fake.ui_count - 1U].error ==
           WALLPAPER_REBIND_ERROR_INTERNAL);
    wallpaper_io_rebind_worker_poll(&worker, 120U);
    assert(fake.begin_stop_calls == 2U);
    assert(fake.stop_calls == 0U);
    assert(worker.transport_session_owned);
    fake.begin_stop_succeeds = true;
    wallpaper_io_rebind_worker_poll(&worker, 130U);
    assert(fake.begin_stop_calls == 3U);
    assert(fake.stop_calls == 0U);
    fake.stop_status = WALLPAPER_IO_REBIND_STOP_QUIESCENT;
    wallpaper_io_rebind_worker_poll(&worker, 140U);
    assert(fake.stop_calls == 1U);
    assert(!worker.transport_session_owned);
    assert(wallpaper_io_rebind_worker_teardown_complete(&worker));
}

static void test_radio_start_command_rejection_preserves_outer_and_old_session(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t rebind_worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &rebind_worker, false,
        &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&rebind_worker));
    assert(wallpaper_io_rebind_worker_radio_start(&rebind_worker, 11U));
    wallpaper_io_rebind_event_t connected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_CONNECTED, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &rebind_worker, &connected, true, 100U);
    arm_worker(&rebind_worker, &fake, &DISTINCT_CANDIDATE, 1000U);

    uint64_t outer_session_epoch = 11U;
    wallpaper_transfer_service_t transfer = {
        .wallpaper_open = true,
        .playback_active = true,
        .staging_live = true,
        .transfer_id = 77U,
        .next_offset = 512U,
    };
    const wallpaper_transfer_service_t transfer_before = transfer;
    const size_t ui_before = fake.ui_count;
    const size_t status_before = fake.publish_count;
    outer_idle_publish_fake_t idle_publish = {
        .succeeds = true,
    };
    command_current_fake_t current = {0};

    assert(!wallpaper_io_rebind_handle_radio_start(
        &rebind_worker, &transfer, &outer_session_epoch,
        12U, fake_command_is_current, fake_before_advertising, &current,
        fake_outer_idle_publish, &idle_publish));
    current.current = true;
    assert(!wallpaper_io_rebind_handle_radio_start(
        &rebind_worker, &transfer, &outer_session_epoch,
        11U, fake_command_is_current, fake_before_advertising, &current,
        fake_outer_idle_publish, &idle_publish));
    assert(!wallpaper_io_rebind_handle_radio_start(
        &rebind_worker, &transfer, &outer_session_epoch,
        12U, fake_command_is_current, fake_before_advertising, &current,
        fake_outer_idle_publish, &idle_publish));
    assert(outer_session_epoch == 11U);
    assert(memcmp(&transfer, &transfer_before, sizeof(transfer)) == 0);
    assert(fake.start_calls == 1U);
    assert(fake.ui_count == ui_before);
    assert(fake.publish_count == status_before);
    assert(idle_publish.calls == 0U);

    fake.recovery_released = true;
    wallpaper_io_rebind_event_t disconnected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_DISCONNECTED, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &rebind_worker, &disconnected, true, 1001U);
    assert(fake.acknowledge_count == 1U);
    assert(candidates_equal(
        &fake.acknowledged_candidates[0], &DISTINCT_CANDIDATE));
}

static void test_raced_orphan_start_is_cleanup_only_and_never_opens_value_session(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false,
        &DISTINCT_CANDIDATE);
    fake.start_result = WALLPAPER_BLE_ADVERTISING_CLEANUP_REQUIRED;
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));

    assert(!wallpaper_io_rebind_worker_radio_start(&worker, 17U));
    assert(worker.transport_session_owned);
    assert(worker.teardown_requested);
    assert(worker.failed_start_cleanup_pending);
    assert(worker.active_session_epoch == 17U);
    assert(fake.ui_statuses[fake.ui_count - 1U].state ==
           WALLPAPER_REBIND_STATE_ERROR);

    fake.stop_status = WALLPAPER_IO_REBIND_STOP_QUIESCENT;
    wallpaper_io_rebind_worker_poll(&worker, 100U);
    assert(fake.begin_stop_calls == 1U);
    assert(fake.stop_calls == 1U);
    assert(!worker.transport_session_owned);
    assert(!worker.failed_start_cleanup_pending);
    assert(worker.teardown_requested);
    assert(worker.active_session_epoch == 17U);
    assert(wallpaper_io_rebind_worker_teardown_complete(&worker));
}

static void test_raced_orphan_cleanup_retains_epoch_until_terminal_drains(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false,
        &DISTINCT_CANDIDATE);
    fake.start_result = WALLPAPER_BLE_ADVERTISING_CLEANUP_REQUIRED;
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(!wallpaper_io_rebind_worker_radio_start(&worker, 19U));

    worker.service->pending_status_token = UINT64_C(71);
    fake.stop_status = WALLPAPER_IO_REBIND_STOP_QUIESCENT;
    wallpaper_io_rebind_worker_poll(&worker, 100U);
    assert(!worker.transport_session_owned);
    assert(!worker.failed_start_cleanup_pending);
    assert(worker.teardown_requested);
    assert(worker.active_session_epoch == 19U);
    assert(!wallpaper_io_rebind_worker_teardown_complete(&worker));

    worker.service->pending_status_token = 0U;
    wallpaper_io_rebind_worker_poll(&worker, 101U);
    assert(worker.active_session_epoch == 19U);
    assert(wallpaper_io_rebind_worker_teardown_complete(&worker));
}

static void test_radio_start_revalidates_between_entry_and_advertising(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t rebind_worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &rebind_worker, false,
        &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&rebind_worker));

    wallpaper_transfer_service_t transfer = {
        .wallpaper_open = false,
        .playback_active = true,
        .negotiated_protocol_version = WALLPAPER_PROTOCOL_VERSION_V2,
    };
    const wallpaper_transfer_service_t before = transfer;
    uint64_t outer_session_epoch = 0U;
    outer_idle_publish_fake_t idle_publish = {.succeeds = true};
    command_current_fake_t current = {
        .current = true,
        .invalidate_before_advertising = true,
    };

    assert(!wallpaper_io_rebind_handle_radio_start(
        &rebind_worker, &transfer, &outer_session_epoch,
        11U, fake_command_is_current, fake_before_advertising, &current,
        fake_outer_idle_publish, &idle_publish));
    assert(current.calls == 3U);
    assert(current.before_advertising_calls == 1U);
    assert(fake.start_calls == 0U);
    assert(fake.begin_stop_calls == 0U);
    assert(outer_session_epoch == 0U);
    assert(memcmp(&transfer, &before, sizeof(transfer)) == 0);
    assert(idle_publish.calls == 0U);
}

static void test_successful_radio_start_publishes_after_outer_epoch_commit(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t rebind_worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &rebind_worker, false,
        &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&rebind_worker));

    wallpaper_transfer_service_t transfer = {
        .playback_active = true,
        .negotiated_protocol_version = WALLPAPER_PROTOCOL_VERSION_V2,
    };
    uint64_t outer_session_epoch = 0U;
    fake.observed_outer_epoch = &outer_session_epoch;
    outer_idle_publish_fake_t idle_publish = {.succeeds = true};
    command_current_fake_t current = {.current = true};
    const size_t ui_before = fake.ui_count;

    assert(wallpaper_io_rebind_handle_radio_start(
        &rebind_worker, &transfer, &outer_session_epoch,
        11U, fake_command_is_current, fake_before_advertising, &current,
        fake_outer_idle_publish, &idle_publish));
    assert(outer_session_epoch == 11U);
    assert(fake.ui_count == ui_before + 1U);
    assert(fake.ui_outer_epochs[ui_before] == 11U);
    assert(fake.ui_statuses[ui_before].state ==
           WALLPAPER_REBIND_STATE_IDLE);
    assert(fake.ui_rebind_states[ui_before] ==
           WALLPAPER_IO_REBIND_UI_IDLE);
    assert(idle_publish.calls == 1U);
}

static void run_failed_radio_start_epoch_case(bool boot_failure)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t rebind_worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &rebind_worker, false,
        &DISTINCT_CANDIDATE);
    if (boot_failure) {
        service_fixture.fake.fail_reconcile = true;
        assert(!wallpaper_io_rebind_worker_reconcile_boot(&rebind_worker));
    } else {
        assert(wallpaper_io_rebind_worker_reconcile_boot(&rebind_worker));
        fake.start_result = WALLPAPER_BLE_ADVERTISING_FAILED;
    }

    wallpaper_transfer_service_t transfer = {0};
    const wallpaper_transfer_service_t before = transfer;
    uint64_t outer_session_epoch = 0U;
    fake.observed_outer_epoch = &outer_session_epoch;
    outer_idle_publish_fake_t idle_publish = {.succeeds = true};
    command_current_fake_t current = {.current = true};
    const size_t ui_before = fake.ui_count;

    assert(!wallpaper_io_rebind_handle_radio_start(
        &rebind_worker, &transfer, &outer_session_epoch,
        11U, fake_command_is_current, fake_before_advertising, &current,
        fake_outer_idle_publish, &idle_publish));
    assert(outer_session_epoch == 0U);
    assert(rebind_worker.active_session_epoch == 0U);
    assert(!rebind_worker.transport_session_owned);
    assert(memcmp(&transfer, &before, sizeof(transfer)) == 0);
    assert(fake.ui_count == ui_before + 1U);
    assert(fake.ui_outer_epochs[ui_before] == 11U);
    assert(fake.ui_statuses[ui_before].state ==
           WALLPAPER_REBIND_STATE_ERROR);
    assert(fake.ui_rebind_states[ui_before] ==
           WALLPAPER_IO_REBIND_UI_TERMINAL);
    assert(idle_publish.calls == 0U);
}

static void test_failed_radio_start_publishes_with_current_command_epoch(void)
{
    run_failed_radio_start_epoch_case(false);
    run_failed_radio_start_epoch_case(true);
}

static void test_stale_radio_start_compensates_each_outer_commit_boundary(void)
{
    for (size_t invalidate_on_call = 4U;
         invalidate_on_call <= 7U; ++invalidate_on_call) {
        fixture_t service_fixture;
        worker_fake_t fake;
        wallpaper_io_rebind_worker_t rebind_worker;
        initialize_worker_fixture(
            &service_fixture, &fake, &rebind_worker, false,
            &DISTINCT_CANDIDATE);
        assert(wallpaper_io_rebind_worker_reconcile_boot(&rebind_worker));

        wallpaper_transfer_service_t transfer = {
            .wallpaper_open = false,
            .playback_active = true,
            .negotiated_protocol_version =
                WALLPAPER_PROTOCOL_VERSION_V2,
        };
        const wallpaper_transfer_service_t before = transfer;
        uint64_t outer_session_epoch = 0U;
        outer_idle_publish_fake_t idle_publish = {.succeeds = true};
        command_current_fake_t current = {
            .invalidate_on_call = invalidate_on_call,
            .current = true,
        };
        const size_t ui_before = fake.ui_count;

        assert(!wallpaper_io_rebind_handle_radio_start(
            &rebind_worker, &transfer, &outer_session_epoch,
            92U, fake_command_is_current, fake_before_advertising, &current,
            fake_outer_idle_publish, &idle_publish));
        assert(fake.start_calls == 1U);
        assert(fake.begin_stop_calls == 1U);
        assert(outer_session_epoch == 0U);
        assert(memcmp(&transfer, &before, sizeof(transfer)) == 0);
        assert(idle_publish.calls == 0U);
        assert(fake.ui_count == ui_before);

        /* Compensation is a durable teardown, not a single begin-stop call. */
        assert(!wallpaper_io_rebind_worker_teardown_complete(
            &rebind_worker));
        fake.stop_status = WALLPAPER_IO_REBIND_STOP_QUIESCENT;
        wallpaper_io_rebind_worker_poll(&rebind_worker, 1U);
        assert(fake.stop_calls == 1U);
        assert(!rebind_worker.advertising_requested);
        assert(!rebind_worker.transport_session_owned);
        assert(wallpaper_io_rebind_worker_teardown_complete(
            &rebind_worker));

        /* Once compensated, a later current session can advertise normally. */
        assert(wallpaper_io_rebind_worker_radio_start(
            &rebind_worker, 93U));
        assert(fake.start_calls == 2U);
        assert(!wallpaper_io_rebind_worker_radio_stop(&rebind_worker));
        wallpaper_io_rebind_worker_poll(&rebind_worker, 2U);
        assert(fake.stop_calls == 2U);
        assert(wallpaper_io_rebind_worker_teardown_complete(
            &rebind_worker));
    }
}

static void test_boot_recovery_failure_disables_advertising(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false, &DISTINCT_CANDIDATE);
    service_fixture.fake.fail_reconcile = true;

    assert(!wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(!wallpaper_io_rebind_worker_radio_start(&worker, 11U));
    assert(fake.start_calls == 0U);
    assert(fake.ui_count == 1U);
    assert(fake.ui_statuses[0].state == WALLPAPER_REBIND_STATE_ERROR);
}

static void test_prepared_durable_owner_boot_forward_uses_recovery_authorization(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, true, &DISTINCT_CANDIDATE);
    publish_armed(
        &service_fixture,
        arm_request(&service_fixture, &DISTINCT_CANDIDATE));
    service_fixture.fake.candidate_bond_live = true;
    assert(wallpaper_owner_store_replace(
        &service_fixture.owners, &OLD_OWNER, &NEW_OWNER, SECURE));
    service_fixture.fake.strict_runtime_authorize = true;
    reboot_fixture_service(&service_fixture);

    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(worker.boot_ready);
    assert(!service_fixture.fake.journal.present);
    assert(service_fixture.fake.operation_calls[OP_AUTHORIZE_CANDIDATE] == 1U);
    assert(service_fixture.fake.last_authorize_context ==
           WALLPAPER_REBIND_AUTHORIZE_BOOT_FORWARD);
    assert(service_fixture.fake.operation_calls[OP_ABORT_STAGING] == 1U);
}

static void test_only_exact_durable_owner_connection_initiates_security(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, true, &SAME_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 12U));

    wallpaper_io_rebind_event_t connected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_CONNECTED, &SAME_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(&worker, &connected, true, 100U);
    assert(fake.authorize_calls == 1U);
    assert(fake.initiate_security_calls == 1U);

    connected.candidate.peer = NEW_OWNER;
    fake.current_candidate = connected.candidate;
    wallpaper_io_rebind_worker_handle_event(&worker, &connected, true, 101U);
    assert(fake.authorize_calls == 1U);
    assert(fake.initiate_security_calls == 1U);
    assert(fake.deauthorize_calls == 1U);

    wallpaper_io_rebind_worker_handle_event(&worker, &connected, false, 102U);
    assert(fake.deauthorize_calls == 1U);
}

static void test_durable_owner_security_failure_deauthorizes_and_disconnects_exact(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, true, &SAME_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 12U));
    wallpaper_io_rebind_event_t connected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_CONNECTED, &SAME_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(&worker, &connected, true, 100U);

    wallpaper_io_rebind_event_t secured = worker_event(
        WALLPAPER_IO_REBIND_EVENT_SECURED, &SAME_CANDIDATE);
    memset(&secured.security, 0, sizeof(secured.security));
    fake.disconnect_succeeds = false;
    wallpaper_io_rebind_worker_handle_event(&worker, &secured, true, 101U);

    assert(fake.deauthorize_calls == 1U);
    assert(fake.disconnect_count == 1U);
    assert(worker.disconnect_retry_marker.valid);
    assert(!worker.disconnect_requested);
    assert(candidates_equal(
        &fake.disconnected_candidates[0], &SAME_CANDIDATE));
    assert(fake.ui_statuses[fake.ui_count - 1U].state ==
           WALLPAPER_REBIND_STATE_ERROR);

    fake.disconnect_succeeds = true;
    wallpaper_io_rebind_worker_poll(&worker, 102U);
    assert(fake.disconnect_count == 2U);
    assert(worker.disconnect_requested);
    assert(!worker.disconnect_retry_marker.valid);

    const unsigned authorize_calls = fake.authorize_calls;
    const unsigned initiate_security_calls =
        fake.initiate_security_calls;
    wallpaper_io_rebind_worker_handle_event(
        &worker, &connected, true, 103U);
    assert(fake.authorize_calls == authorize_calls);
    assert(fake.initiate_security_calls == initiate_security_calls);
}

static void test_same_identity_lost_bond_request_preempts_auth_failure_disconnect(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, true, &SAME_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 12U));
    wallpaper_io_rebind_event_t connected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_CONNECTED, &SAME_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &connected, true, 100U);
    assert(fake.initiate_security_calls == 1U);

    fake.rebind_request_pending = true;
    wallpaper_io_rebind_event_t failed = worker_event(
        WALLPAPER_IO_REBIND_EVENT_SECURED, &SAME_CANDIDATE);
    memset(&failed.security, 0, sizeof(failed.security));
    wallpaper_io_rebind_worker_handle_event(
        &worker, &failed, true, 101U);
    assert(fake.deauthorize_calls == 1U);
    assert(fake.disconnect_count == 0U);

    fake.rebind_request_pending = false;
    arm_worker(&worker, &fake, &SAME_CANDIDATE, 102U);
    assert(service_fixture.service.session.active);
    assert(!service_fixture.fake.old_bond_exists);
    assert(fake.repeat_ready_calls == 1U);
    assert(fake.disconnect_count == 0U);
    assert(fake.published_statuses[fake.publish_count - 1U].state ==
           WALLPAPER_REBIND_STATE_ARMED);
}

static void test_decode_before_uniform_rng_and_exact_publication_completion(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false, &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 11U));
    const size_t ui_before_arm = fake.ui_count;

    arm_worker(&worker, &fake, &DISTINCT_CANDIDATE, 1000U);
    assert(candidates_equal(
        &fake.published_candidates[0], &DISTINCT_CANDIDATE));
    assert(fake.ui_count == ui_before_arm + 1U);

    wallpaper_io_rebind_event_t retry = worker_event(
        WALLPAPER_IO_REBIND_EVENT_FRAME, &DISTINCT_CANDIDATE);
    uint8_t retry_frame[WALLPAPER_REBIND_REQUEST_BYTES];
    make_request_frame(retry_frame, WALLPAPER_REBIND_OPCODE_REQUEST,
                       REQUEST.nonce);
    decode_worker_frame(&retry, retry_frame, sizeof(retry_frame));
    wallpaper_io_rebind_worker_handle_event(&worker, &retry, true, 1001U);
    assert(fake.random_index == 2U);
    assert(fake.published_statuses[1].state ==
           WALLPAPER_REBIND_STATE_ARMED);

    const size_t ui_before_busy = fake.ui_count;
    uint8_t other_nonce[16];
    memset(other_nonce, 0x5a, sizeof(other_nonce));
    make_request_frame(retry_frame, WALLPAPER_REBIND_OPCODE_REQUEST,
                       other_nonce);
    decode_worker_frame(&retry, retry_frame, sizeof(retry_frame));
    wallpaper_io_rebind_worker_handle_event(&worker, &retry, true, 1002U);
    assert(fake.random_index == 2U);
    assert(fake.published_statuses[2].state ==
           WALLPAPER_REBIND_STATE_BUSY);
    assert(fake.ui_count == ui_before_busy);
    assert(fake.ui_rebind_states[fake.ui_count - 1U] ==
           WALLPAPER_IO_REBIND_UI_ARMED);
    assert(strcmp(fake.ui_passkeys[fake.ui_count - 1U], "000007") == 0);

    retry_frame[0] = 'X';
    decode_worker_frame(&retry, retry_frame, sizeof(retry_frame));
    wallpaper_io_rebind_worker_handle_event(&worker, &retry, true, 1003U);
    assert(fake.random_index == 2U);
    assert(fake.published_statuses[3].state ==
           WALLPAPER_REBIND_STATE_ERROR);
    assert(fake.published_statuses[3].error ==
           WALLPAPER_REBIND_ERROR_BAD_FORMAT);
    assert(memcmp(fake.published_statuses[3].nonce,
                  &retry_frame[8], 16U) == 0);
}

static void test_value_only_ui_tracks_exact_pairing_and_terminal(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false, &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 11U));
    arm_worker(&worker, &fake, &DISTINCT_CANDIDATE, 1000U);

    wallpaper_io_rebind_event_t pairing = worker_event(
        WALLPAPER_IO_REBIND_EVENT_PASSKEY_DISPLAYED,
        &DISTINCT_CANDIDATE);
    const size_t ui_before_pairing = fake.ui_count;
    wallpaper_io_rebind_worker_handle_event(
        &worker, &pairing, true, 1001U);
    assert(fake.ui_count == ui_before_pairing + 1U);
    assert(fake.ui_rebind_states[ui_before_pairing] ==
           WALLPAPER_IO_REBIND_UI_PAIRING);
    assert(fake.ui_statuses[ui_before_pairing].remaining_seconds == 30U);
    assert(fake.ui_statuses[ui_before_pairing].error ==
           WALLPAPER_REBIND_ERROR_NONE);
    assert(strcmp(fake.ui_passkeys[ui_before_pairing], "000007") == 0);

    const size_t ui_before_stale = fake.ui_count;
    wallpaper_io_rebind_worker_handle_event(
        &worker, &pairing, false, 1002U);
    assert(fake.ui_count == ui_before_stale);
    assert(fake.ui_rebind_states[fake.ui_count - 1U] ==
           WALLPAPER_IO_REBIND_UI_PAIRING);

    wallpaper_io_rebind_worker_poll(&worker, 31000U);
    assert(fake.ui_rebind_states[fake.ui_count - 1U] ==
           WALLPAPER_IO_REBIND_UI_TERMINAL);
    assert(fake.ui_statuses[fake.ui_count - 1U].state ==
           WALLPAPER_REBIND_STATE_EXPIRED);
    assert(fake.ui_statuses[fake.ui_count - 1U].error ==
           WALLPAPER_REBIND_ERROR_EXPIRED);
    assert(fake.ui_statuses[fake.ui_count - 1U].remaining_seconds == 0U);
    assert(fake.ui_passkeys[fake.ui_count - 1U][0] == '\0');
}

static void test_publication_race_does_not_expose_stale_passkey(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false, &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 11U));
    const size_t ui_before = fake.ui_count;

    fake.replace_current_on_publish = true;
    fake.replacement_candidate = SAME_CANDIDATE;
    wallpaper_io_rebind_event_t request = worker_event(
        WALLPAPER_IO_REBIND_EVENT_FRAME, &DISTINCT_CANDIDATE);
    uint8_t frame[WALLPAPER_REBIND_REQUEST_BYTES];
    make_request_frame(
        frame, WALLPAPER_REBIND_OPCODE_REQUEST, REQUEST.nonce);
    decode_worker_frame(&request, frame, sizeof(frame));
    fake.random_values[0] = UINT32_C(1000007);
    fake.random_count = 1U;
    wallpaper_io_rebind_worker_handle_event(
        &worker, &request, true, 1000U);

    assert(fake.publish_count == 1U);
    assert(candidates_equal(
        &fake.published_candidates[0], &DISTINCT_CANDIDATE));
    assert(candidates_equal(
        &fake.current_candidate, &SAME_CANDIDATE));
    assert(fake.ui_count == ui_before);
    assert(fake.ui_rebind_states[ui_before - 1U] ==
           WALLPAPER_IO_REBIND_UI_IDLE);
    assert(fake.ui_passkeys[ui_before - 1U][0] == '\0');
}

static void test_pairing_marker_does_not_leak_from_stale_a_to_b(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false, &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 11U));
    wallpaper_io_rebind_event_t connected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_CONNECTED, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &connected, true, 999U);
    arm_worker(&worker, &fake, &DISTINCT_CANDIDATE, 1000U);

    wallpaper_io_rebind_event_t pairing = worker_event(
        WALLPAPER_IO_REBIND_EVENT_PASSKEY_DISPLAYED,
        &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &pairing, true, 1001U);
    assert(fake.ui_rebind_states[fake.ui_count - 1U] ==
           WALLPAPER_IO_REBIND_UI_PAIRING);

    wallpaper_rebind_candidate_t replacement = DISTINCT_CANDIDATE;
    ++replacement.connection_incarnation;
    ++replacement.connection_handle;
    replacement.peer = OLD_OWNER;
    fake.replace_current_on_publish = true;
    fake.replacement_candidate = replacement;
    wallpaper_io_rebind_event_t cancel = worker_event(
        WALLPAPER_IO_REBIND_EVENT_FRAME, &DISTINCT_CANDIDATE);
    uint8_t cancel_frame[WALLPAPER_REBIND_REQUEST_BYTES];
    make_request_frame(cancel_frame, WALLPAPER_REBIND_OPCODE_CANCEL,
                       REQUEST.nonce);
    decode_worker_frame(&cancel, cancel_frame, sizeof(cancel_frame));
    const size_t ui_before_cancel = fake.ui_count;
    wallpaper_io_rebind_worker_handle_event(
        &worker, &cancel, true, 1002U);
    assert(fake.ui_count == ui_before_cancel);

    fake.recovery_released = true;
    wallpaper_io_rebind_event_t disconnected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_DISCONNECTED,
        &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &disconnected, true, 1003U);
    wallpaper_io_rebind_worker_poll(&worker, 1004U);

    wallpaper_io_rebind_event_t replacement_connected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_CONNECTED, &replacement);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &replacement_connected, true, 1005U);
    fake.random_index = 0U;
    arm_worker(&worker, &fake, &replacement, 1006U);
    assert(fake.ui_rebind_states[fake.ui_count - 1U] ==
           WALLPAPER_IO_REBIND_UI_ARMED);
}

static void test_pairing_marker_migrates_only_with_accepted_identity(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, true, &PRIVACY_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 13U));
    wallpaper_io_rebind_event_t connected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_CONNECTED, &PRIVACY_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &connected, true, 999U);
    arm_worker(&worker, &fake, &PRIVACY_CANDIDATE, 1000U);

    wallpaper_io_rebind_event_t pairing = worker_event(
        WALLPAPER_IO_REBIND_EVENT_PASSKEY_DISPLAYED,
        &PRIVACY_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &pairing, true, 1001U);
    assert(fake.ui_rebind_states[fake.ui_count - 1U] ==
           WALLPAPER_IO_REBIND_UI_PAIRING);

    wallpaper_io_rebind_event_t identity = worker_event(
        WALLPAPER_IO_REBIND_EVENT_IDENTITY_RESOLVED,
        &RESOLVED_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &identity, true, 1002U);
    assert(wallpaper_io_rebind_marker_matches(
        &worker.pairing_marker, &RESOLVED_CANDIDATE));

    wallpaper_rebind_candidate_t rejected_candidate = RESOLVED_CANDIDATE;
    rejected_candidate.peer = (wallpaper_owner_identity_t){
        .bytes = {10U, 11U, 12U}, .length = 3U,
    };
    wallpaper_io_rebind_event_t rejected_identity = worker_event(
        WALLPAPER_IO_REBIND_EVENT_IDENTITY_RESOLVED,
        &rejected_candidate);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &rejected_identity, true, 1003U);
    assert(wallpaper_io_rebind_marker_matches(
        &worker.pairing_marker, &RESOLVED_CANDIDATE));
    wallpaper_io_rebind_worker_handle_event(
        &worker, &identity, false, 1004U);
    assert(wallpaper_io_rebind_marker_matches(
        &worker.pairing_marker, &RESOLVED_CANDIDATE));

    fake.current_candidate = RESOLVED_CANDIDATE;
    wallpaper_io_rebind_event_t resolved_pairing = worker_event(
        WALLPAPER_IO_REBIND_EVENT_PASSKEY_DISPLAYED,
        &RESOLVED_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &resolved_pairing, true, 1005U);
    assert(fake.ui_rebind_states[fake.ui_count - 1U] ==
           WALLPAPER_IO_REBIND_UI_PAIRING);
}

static void test_same_identity_repeat_readiness_follows_durable_old_bond_delete(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, true, &SAME_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 12U));

    arm_worker(&worker, &fake, &SAME_CANDIDATE, 1000U);
    assert(fake.repeat_ready_calls == 1U);
    assert(service_fixture.fake.operation_calls[OP_DELETE_OLD] == 1U);
}

static void test_failed_publication_and_repeat_readiness_roll_back(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false, &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 11U));
    wallpaper_io_rebind_event_t connected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_CONNECTED, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &connected, true, 999U);
    fake.publish_succeeds = false;
    wallpaper_io_rebind_event_t failed_publication = worker_event(
        WALLPAPER_IO_REBIND_EVENT_FRAME, &DISTINCT_CANDIDATE);
    uint8_t failed_frame[WALLPAPER_REBIND_REQUEST_BYTES];
    make_request_frame(
        failed_frame, WALLPAPER_REBIND_OPCODE_REQUEST, REQUEST.nonce);
    decode_worker_frame(
        &failed_publication, failed_frame, sizeof(failed_frame));
    fake.random_values[0] = UINT32_C(1000007);
    fake.random_count = 1U;
    wallpaper_io_rebind_worker_handle_event(
        &worker, &failed_publication, true, 1000U);
    assert(!service_fixture.service.session.active);
    assert(service_fixture.fake.operation_calls[OP_DISCONNECT] == 1U);
    assert(fake.ui_statuses[fake.ui_count - 1U].state ==
           WALLPAPER_REBIND_STATE_ERROR);

    initialize_worker_fixture(
        &service_fixture, &fake, &worker, true, &SAME_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 12U));
    fake.repeat_ready_succeeds = false;
    wallpaper_io_rebind_event_t request = worker_event(
        WALLPAPER_IO_REBIND_EVENT_FRAME, &SAME_CANDIDATE);
    uint8_t frame[WALLPAPER_REBIND_REQUEST_BYTES];
    make_request_frame(
        frame, WALLPAPER_REBIND_OPCODE_REQUEST, REQUEST.nonce);
    decode_worker_frame(&request, frame, sizeof(frame));
    fake.random_values[0] = UINT32_C(1000007);
    fake.random_count = 1U;
    wallpaper_io_rebind_worker_handle_event(
        &worker, &request, true, 1000U);
    assert(fake.repeat_ready_calls == 1U);
    assert(fake.publish_count == 0U);
    assert(!service_fixture.service.session.active);
    assert(wallpaper_owner_store_matches(
        &service_fixture.owners, OLD_OWNER));
    assert(service_fixture.fake.operation_calls[OP_DISCONNECT] == 1U);
}

static void test_stale_events_and_polling_fail_closed(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false, &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 11U));

    wallpaper_io_rebind_event_t frame = worker_event(
        WALLPAPER_IO_REBIND_EVENT_FRAME, &DISTINCT_CANDIDATE);
    uint8_t request_frame[WALLPAPER_REBIND_REQUEST_BYTES];
    make_request_frame(request_frame, WALLPAPER_REBIND_OPCODE_REQUEST,
                       REQUEST.nonce);
    decode_worker_frame(&frame, request_frame, sizeof(request_frame));
    wallpaper_io_rebind_worker_handle_event(&worker, &frame, false, 1000U);
    assert(fake.publish_count == 0U);
    assert(fake.random_index == 0U);

    arm_worker(&worker, &fake, &DISTINCT_CANDIDATE, 1000U);
    wallpaper_io_rebind_event_t pairing = worker_event(
        WALLPAPER_IO_REBIND_EVENT_PASSKEY_DISPLAYED,
        &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(&worker, &pairing, false, 1001U);
    assert(fake.ui_count == 2U);

    fake.candidate_current = false;
    wallpaper_io_rebind_worker_poll(&worker, 30999U);
    assert(fake.ui_count == 2U);
    wallpaper_io_rebind_worker_poll(&worker, 31000U);
    assert(fake.publish_count == 1U);

    fake.candidate_current = true;
    wallpaper_io_rebind_worker_poll(&worker, 30999U);
    assert(fake.ui_statuses[fake.ui_count - 1U].state ==
           WALLPAPER_REBIND_STATE_ARMED);
    wallpaper_io_rebind_worker_poll(&worker, 31000U);
    assert(fake.published_statuses[fake.publish_count - 1U].state ==
           WALLPAPER_REBIND_STATE_EXPIRED);
    assert(fake.disconnect_count == 1U);
    assert(candidates_equal(
        &fake.disconnected_candidates[0], &DISTINCT_CANDIDATE));
}

static void test_identity_fifo_success_aborts_staging_and_uses_result_stamp(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, true, &PRIVACY_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 13U));
    wallpaper_io_rebind_event_t connected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_CONNECTED, &PRIVACY_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &connected, true, 999U);
    arm_worker(&worker, &fake, &PRIVACY_CANDIDATE, 1000U);

    wallpaper_io_rebind_event_t identity = worker_event(
        WALLPAPER_IO_REBIND_EVENT_IDENTITY_RESOLVED,
        &RESOLVED_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(&worker, &identity, true, 1001U);
    assert(service_fixture.fake.operation_calls[OP_MIGRATE_CANDIDATE] == 1U);
    assert(candidates_equal(
        &worker.connected_candidate, &RESOLVED_CANDIDATE));

    wallpaper_rebind_candidate_t rejected_candidate = RESOLVED_CANDIDATE;
    rejected_candidate.peer = (wallpaper_owner_identity_t){
        .bytes = {10U, 11U, 12U}, .length = 3U,
    };
    wallpaper_io_rebind_event_t rejected_identity = worker_event(
        WALLPAPER_IO_REBIND_EVENT_IDENTITY_RESOLVED,
        &rejected_candidate);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &rejected_identity, true, 1002U);
    assert(service_fixture.fake.operation_calls[OP_MIGRATE_CANDIDATE] == 1U);
    assert(candidates_equal(
        &worker.connected_candidate, &RESOLVED_CANDIDATE));

    wallpaper_io_rebind_event_t duplicate_identity = identity;
    wallpaper_io_rebind_worker_handle_event(
        &worker, &duplicate_identity, true, 1003U);
    assert(service_fixture.fake.operation_calls[OP_MIGRATE_CANDIDATE] == 1U);
    assert(candidates_equal(
        &worker.connected_candidate, &RESOLVED_CANDIDATE));

    wallpaper_rebind_candidate_t inexact_candidate = RESOLVED_CANDIDATE;
    ++inexact_candidate.connection_handle;
    wallpaper_io_rebind_event_t inexact_identity = worker_event(
        WALLPAPER_IO_REBIND_EVENT_IDENTITY_RESOLVED,
        &inexact_candidate);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &inexact_identity, true, 1004U);
    assert(candidates_equal(
        &worker.connected_candidate, &RESOLVED_CANDIDATE));

    service_fixture.fake.candidate_exists = true;
    service_fixture.fake.candidate_bond_live = true;
    service_fixture.fake.candidate = RESOLVED_CANDIDATE.peer;
    fake.current_candidate = RESOLVED_CANDIDATE;
    wallpaper_io_rebind_event_t secured = worker_event(
        WALLPAPER_IO_REBIND_EVENT_SECURED, &RESOLVED_CANDIDATE);
    secured.security = SECURE;
    wallpaper_io_rebind_worker_handle_event(&worker, &secured, true, 1005U);
    assert(service_fixture.fake.operation_calls[OP_VERIFY_CANDIDATE] == 1U);
    assert(service_fixture.fake.operation_calls[OP_ABORT_STAGING] == 1U);
    assert(worker.connected_owner);
    assert(fake.published_statuses[fake.publish_count - 1U].state ==
           WALLPAPER_REBIND_STATE_SUCCEEDED);
    assert(fake.ui_rebind_states[fake.ui_count - 1U] ==
           WALLPAPER_IO_REBIND_UI_SUCCEEDED);
    assert(fake.ui_statuses[fake.ui_count - 1U].error ==
           WALLPAPER_REBIND_ERROR_NONE);
    assert(fake.ui_passkeys[fake.ui_count - 1U][0] == '\0');
    assert(candidates_equal(
        &fake.published_candidates[fake.publish_count - 1U],
        &RESOLVED_CANDIDATE));

    assert(!wallpaper_io_rebind_worker_radio_stop(&worker));
    assert(fake.disconnect_count == 1U);
    assert(candidates_equal(
        &fake.disconnected_candidates[0], &RESOLVED_CANDIDATE));
    wallpaper_io_rebind_event_t resolved_disconnect = worker_event(
        WALLPAPER_IO_REBIND_EVENT_DISCONNECTED,
        &RESOLVED_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &resolved_disconnect, true, 1006U);
    assert(fake.stop_acknowledge_count == 1U);
    assert(candidates_equal(
        &fake.stop_acknowledged_candidates[0],
        &RESOLVED_CANDIDATE));
    fake.stop_status = WALLPAPER_IO_REBIND_STOP_QUIESCENT;
    wallpaper_io_rebind_worker_poll(&worker, 1007U);
    assert(fake.stop_calls == 1U);
    assert(wallpaper_io_rebind_worker_teardown_complete(&worker));
}

static void test_exact_disconnect_cleanup_ack_and_stale_or_acknowledged_rejection(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false, &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 11U));
    arm_worker(&worker, &fake, &DISTINCT_CANDIDATE, 1000U);

    wallpaper_io_rebind_event_t disconnected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_DISCONNECTED, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &disconnected, false, 1001U);
    assert(fake.acknowledge_count == 0U);
    assert(service_fixture.fake.operation_calls[OP_CLEAR_JOURNAL] == 0U);

    /* Models GAP disconnect_finish preceding the worker's exact ack. */
    fake.recovery_released = true;
    wallpaper_io_rebind_worker_handle_event(
        &worker, &disconnected, true, 1002U);
    assert(service_fixture.fake.operation_calls[OP_CLEAR_JOURNAL] == 1U);
    assert(fake.acknowledge_count == 1U);
    assert(fake.stop_acknowledge_count == 0U);
    assert(candidates_equal(
        &fake.acknowledged_candidates[0], &DISTINCT_CANDIDATE));
    assert(worker.recovery_blocked);
    assert(fake.release_query_count == 0U);

    wallpaper_io_rebind_worker_poll(&worker, 1003U);
    assert(fake.release_query_count == 1U);
    assert(candidates_equal(
        &fake.released_candidates[0], &DISTINCT_CANDIDATE));
    assert(!worker.recovery_blocked);

    wallpaper_io_rebind_worker_handle_event(
        &worker, &disconnected, false, 1004U);
    assert(fake.acknowledge_count == 1U);
}

static void test_unowned_callback_busy_is_internal_and_disconnects_after_publish(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false, &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 11U));
    wallpaper_io_rebind_event_t connected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_CONNECTED, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(&worker, &connected, true, 100U);

    wallpaper_io_rebind_event_t busy = worker_event(
        WALLPAPER_IO_REBIND_EVENT_BUSY, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(&worker, &busy, true, 101U);
    assert(fake.clear_candidate_calls == 1U);
    assert(fake.publish_count == 1U);
    assert(fake.published_statuses[0].state == WALLPAPER_REBIND_STATE_ERROR);
    assert(fake.published_statuses[0].error == WALLPAPER_REBIND_ERROR_INTERNAL);
    assert(fake.disconnect_count == 1U);
    assert(fake.random_index == 0U);
    assert(!service_fixture.service.session.active);
}

static void test_callback_busy_during_armed_cleanup_retains_internal_ui(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false, &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 11U));
    wallpaper_io_rebind_event_t connected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_CONNECTED, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(&worker, &connected, true, 100U);
    arm_worker(&worker, &fake, &DISTINCT_CANDIDATE, 1000U);

    wallpaper_io_rebind_event_t busy = worker_event(
        WALLPAPER_IO_REBIND_EVENT_BUSY, &DISTINCT_CANDIDATE);
    fake.disconnect_succeeds = false;
    wallpaper_io_rebind_worker_handle_event(&worker, &busy, true, 1001U);
    assert(fake.ui_statuses[fake.ui_count - 1U].state ==
           WALLPAPER_REBIND_STATE_ERROR);
    assert(fake.ui_statuses[fake.ui_count - 1U].error ==
           WALLPAPER_REBIND_ERROR_INTERNAL);
    const size_t busy_ui_count = fake.ui_count;
    wallpaper_io_rebind_worker_poll(&worker, 1001U);
    wallpaper_io_rebind_worker_poll(&worker, 1002U);
    wallpaper_io_rebind_worker_poll(&worker, 1003U);
    assert(fake.ui_count == busy_ui_count);
    assert(fake.ui_statuses[fake.ui_count - 1U].state ==
           WALLPAPER_REBIND_STATE_ERROR);
    assert(fake.ui_statuses[fake.ui_count - 1U].error ==
           WALLPAPER_REBIND_ERROR_INTERNAL);

    wallpaper_io_rebind_event_t disconnected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_DISCONNECTED, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &disconnected, true, 1004U);
    assert(!service_fixture.service.session.active);
    assert(fake.acknowledge_count == 1U);
    assert(fake.ui_count > busy_ui_count);
    assert(fake.ui_statuses[fake.ui_count - 1U].state ==
           WALLPAPER_REBIND_STATE_ERROR);
    assert(fake.ui_statuses[fake.ui_count - 1U].error ==
           WALLPAPER_REBIND_ERROR_INTERNAL);
}

static void test_busy_ui_rechecks_candidate_after_status_and_recovery(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false, &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 11U));
    wallpaper_io_rebind_event_t connected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_CONNECTED, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &connected, true, 100U);
    arm_worker(&worker, &fake, &DISTINCT_CANDIDATE, 1000U);

    wallpaper_rebind_candidate_t replacement = DISTINCT_CANDIDATE;
    ++replacement.connection_incarnation;
    ++replacement.connection_handle;
    replacement.peer = OLD_OWNER;
    fake.replace_current_on_publish = true;
    fake.replacement_candidate = replacement;
    const size_t ui_before_busy = fake.ui_count;
    const size_t status_before_busy = fake.publish_count;
    wallpaper_io_rebind_event_t busy = worker_event(
        WALLPAPER_IO_REBIND_EVENT_BUSY, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &busy, true, 1001U);

    assert(fake.publish_count == status_before_busy + 1U);
    assert(fake.published_statuses[status_before_busy].error ==
           WALLPAPER_REBIND_ERROR_INTERNAL);
    assert(fake.disconnect_count == 1U);
    assert(candidates_equal(
        &fake.disconnected_candidates[0], &DISTINCT_CANDIDATE));
    assert(fake.ui_count == ui_before_busy);

    wallpaper_io_rebind_event_t stale_disconnected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_DISCONNECTED,
        &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &stale_disconnected, true, 1002U);

    assert(fake.acknowledge_count == 1U);
    assert(fake.ui_count == ui_before_busy);
    assert(!worker.connected);
    assert(candidates_equal(
        &fake.current_candidate, &replacement));

    wallpaper_io_rebind_event_t replacement_connected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_CONNECTED, &replacement);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &replacement_connected, true, 1003U);
    assert(worker.connected);
    assert(candidates_equal(
        &worker.connected_candidate, &replacement));
}

static void test_matching_cancel_and_a_to_b_publication_race_fail_closed(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false, &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 11U));
    arm_worker(&worker, &fake, &DISTINCT_CANDIDATE, 1000U);

    wallpaper_rebind_candidate_t replacement = DISTINCT_CANDIDATE;
    replacement.connection_incarnation++;
    replacement.connection_handle++;
    replacement.peer = OLD_OWNER;
    fake.replace_current_on_publish = true;
    fake.replacement_candidate = replacement;

    wallpaper_io_rebind_event_t cancel = worker_event(
        WALLPAPER_IO_REBIND_EVENT_FRAME, &DISTINCT_CANDIDATE);
    uint8_t cancel_frame[WALLPAPER_REBIND_REQUEST_BYTES];
    make_request_frame(cancel_frame, WALLPAPER_REBIND_OPCODE_CANCEL,
                       REQUEST.nonce);
    decode_worker_frame(&cancel, cancel_frame, sizeof(cancel_frame));
    const size_t ui_before_cancel = fake.ui_count;
    wallpaper_io_rebind_worker_handle_event(&worker, &cancel, true, 1001U);

    assert(fake.published_statuses[fake.publish_count - 1U].state ==
           WALLPAPER_REBIND_STATE_CANCELED);
    assert(fake.ui_count == ui_before_cancel);
    assert(fake.ui_rebind_states[fake.ui_count - 1U] ==
           WALLPAPER_IO_REBIND_UI_ARMED);
    assert(strcmp(fake.ui_passkeys[fake.ui_count - 1U], "000007") == 0);
    assert(fake.disconnect_count == 1U);
    assert(candidates_equal(
        &fake.disconnected_candidates[0], &DISTINCT_CANDIDATE));
    assert(!candidates_equal(
        &fake.disconnected_candidates[0], &replacement));
}

static void test_cleanup_failure_retains_fault_but_allows_fail_closed_shutdown(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false, &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 11U));
    wallpaper_io_rebind_event_t connected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_CONNECTED, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &connected, true, 999U);
    arm_worker(&worker, &fake, &DISTINCT_CANDIDATE, 1000U);
    service_fixture.fake.fail_reconcile = true;
    fake.stop_status = WALLPAPER_IO_REBIND_STOP_QUIESCENT;
    fake.require_stop_ack_for_quiescent = true;
    assert(!wallpaper_io_rebind_worker_radio_stop(&worker));
    assert(fake.stop_calls == 0U);

    wallpaper_io_rebind_event_t disconnected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_DISCONNECTED, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &disconnected, true, 1001U);

    assert(fake.acknowledge_count == 0U);
    assert(fake.stop_acknowledge_count == 1U);
    assert(candidates_equal(
        &fake.stop_acknowledged_candidates[0], &DISTINCT_CANDIDATE));
    assert(service_fixture.fake.journal.present);
    assert(!service_fixture.service.session.active);
    assert(fake.stop_calls == 0U);
    assert(!wallpaper_io_rebind_worker_teardown_complete(&worker));

    /*
     * The durable journal fault must remain fail-closed, but an already
     * disconnected transport must still become quiescent so shutdown can
     * deinitialize instead of timing out forever.
     */
    wallpaper_io_rebind_worker_poll(&worker, 1002U);
    assert(service_fixture.fake.journal.present);
    assert(fake.acknowledge_count == 0U);
    assert(fake.stop_acknowledge_count == 1U);
    assert(fake.stop_calls == 1U);
    assert(wallpaper_io_rebind_worker_teardown_complete(&worker));
    assert(!wallpaper_io_rebind_worker_radio_start(&worker, 12U));
}

static void test_fault_before_stop_retries_exact_stop_only_recovery(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false, &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 11U));
    wallpaper_io_rebind_event_t connected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_CONNECTED, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &connected, true, 999U);
    arm_worker(&worker, &fake, &DISTINCT_CANDIDATE, 1000U);

    service_fixture.fake.fail_reconcile = true;
    wallpaper_io_rebind_event_t disconnected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_DISCONNECTED, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &disconnected, true, 1001U);
    assert(worker.recovery_blocked);
    assert(worker.recovery_fault_latched);
    assert(fake.stop_acknowledge_count == 0U);
    assert(service_fixture.fake.journal.present);

    fake.stop_status = WALLPAPER_IO_REBIND_STOP_QUIESCENT;
    fake.require_stop_ack_for_quiescent = true;
    fake.stop_acknowledge_succeeds = false;
    assert(!wallpaper_io_rebind_worker_radio_stop(&worker));
    assert(fake.stop_acknowledge_count == 1U);
    assert(candidates_equal(
        &fake.stop_acknowledged_candidates[0], &DISTINCT_CANDIDATE));
    assert(!wallpaper_io_rebind_worker_teardown_complete(&worker));

    /* A transient stop-ack rejection must retry the saved exact candidate. */
    fake.stop_acknowledge_succeeds = true;
    wallpaper_io_rebind_worker_poll(&worker, 1002U);
    assert(fake.stop_acknowledge_count == 2U);
    assert(candidates_equal(
        &fake.stop_acknowledged_candidates[1], &DISTINCT_CANDIDATE));
    assert(fake.stop_status_query_count == 1U);
    assert(fake.stop_status_candidate_valid[0]);
    assert(candidates_equal(
        &fake.stop_status_candidates[0], &DISTINCT_CANDIDATE));
    assert(service_fixture.fake.journal.present);
    assert(worker.recovery_fault_latched);
    assert(wallpaper_io_rebind_worker_teardown_complete(&worker));
    assert(!wallpaper_io_rebind_worker_radio_start(&worker, 12U));
}

static void test_fault_stop_reconnect_advances_exact_recovery_candidate(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false, &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 11U));
    wallpaper_io_rebind_event_t connected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_CONNECTED, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &connected, true, 999U);
    arm_worker(&worker, &fake, &DISTINCT_CANDIDATE, 1000U);

    service_fixture.fake.fail_reconcile = true;
    wallpaper_io_rebind_event_t disconnected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_DISCONNECTED, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &disconnected, true, 1001U);
    assert(worker.recovery_blocked);
    assert(worker.recovery_fault_latched);
    assert(service_fixture.fake.journal.present);

    wallpaper_rebind_candidate_t replacement = DISTINCT_CANDIDATE;
    ++replacement.connection_incarnation;
    ++replacement.connection_handle;
    replacement.peer = OLD_OWNER;
    fake.stop_replacement_candidate = replacement;
    fake.stop_status = WALLPAPER_IO_REBIND_STOP_RECONNECT;
    fake.disconnect_succeeds = false;
    assert(!wallpaper_io_rebind_worker_radio_stop(&worker));
    assert(fake.stop_acknowledge_count == 1U);
    const size_t disconnects_before_replacement = fake.disconnect_count;
    wallpaper_io_rebind_worker_poll(&worker, 1002U);
    assert(worker.connected);
    assert(candidates_equal(&worker.connected_candidate, &replacement));
    assert(fake.disconnect_count == disconnects_before_replacement + 1U);
    assert(candidates_equal(
        &fake.disconnected_candidates[fake.disconnect_count - 1U],
        &replacement));
    assert(!worker.disconnect_requested);

    /* Generic stop polling must retry B even though durable fault stays set. */
    fake.disconnect_succeeds = true;
    wallpaper_io_rebind_worker_poll(&worker, 1003U);
    assert(fake.disconnect_count == disconnects_before_replacement + 2U);
    assert(candidates_equal(
        &fake.disconnected_candidates[fake.disconnect_count - 1U],
        &replacement));
    assert(worker.disconnect_requested);

    fake.stop_status = WALLPAPER_IO_REBIND_STOP_BLOCKED;
    wallpaper_io_rebind_event_t replacement_disconnected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_DISCONNECTED, &replacement);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &replacement_disconnected, true, 1004U);
    assert(fake.stop_acknowledge_count == 2U);
    assert(candidates_equal(
        &fake.stop_acknowledged_candidates[1], &replacement));
    assert(service_fixture.fake.journal.present);
    assert(worker.recovery_fault_latched);

    fake.stop_status = WALLPAPER_IO_REBIND_STOP_QUIESCENT;
    wallpaper_io_rebind_worker_poll(&worker, 1005U);
    assert(fake.stop_calls == 1U);
    assert(wallpaper_io_rebind_worker_teardown_complete(&worker));
    assert(!wallpaper_io_rebind_worker_radio_start(&worker, 12U));
}

static void test_radio_stop_waits_for_disconnect_cleanup_before_completion(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false, &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 11U));
    wallpaper_io_rebind_event_t connected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_CONNECTED, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(&worker, &connected, true, 100U);

    assert(!wallpaper_io_rebind_worker_radio_stop(&worker));
    assert(fake.stop_calls == 0U);
    assert(fake.disconnect_count == 1U);
    assert(!wallpaper_io_rebind_worker_teardown_complete(&worker));

    wallpaper_io_rebind_event_t disconnected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_DISCONNECTED, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &disconnected, true, 101U);
    assert(fake.acknowledge_count == 0U);
    assert(fake.stop_acknowledge_count == 1U);
    assert(candidates_equal(
        &fake.stop_acknowledged_candidates[0], &DISTINCT_CANDIDATE));
    assert(fake.stop_calls == 0U);
    assert(!wallpaper_io_rebind_worker_teardown_complete(&worker));

    /* Ack is accepted while GAP disconnect_finish is still pending. */
    wallpaper_rebind_candidate_t replacement = DISTINCT_CANDIDATE;
    ++replacement.connection_incarnation;
    ++replacement.connection_handle;
    replacement.peer = OLD_OWNER;
    fake.current_candidate = replacement;
    wallpaper_io_rebind_worker_poll(&worker, 102U);
    wallpaper_io_rebind_worker_poll(&worker, 103U);
    assert(fake.stop_status_query_count == 2U);
    assert(candidates_equal(
        &fake.stop_status_candidates[0], &DISTINCT_CANDIDATE));
    assert(candidates_equal(
        &fake.stop_status_candidates[1], &DISTINCT_CANDIDATE));
    assert(fake.stop_calls == 0U);
    assert(!wallpaper_io_rebind_worker_teardown_complete(&worker));

    fake.stop_replacement_candidate = replacement;
    fake.stop_status = WALLPAPER_IO_REBIND_STOP_RECONNECT;
    wallpaper_io_rebind_worker_poll(&worker, 104U);
    assert(fake.stop_status_query_count == 3U);
    assert(candidates_equal(
        &fake.stop_status_candidates[2], &DISTINCT_CANDIDATE));
    assert(worker.connected);
    assert(candidates_equal(
        &worker.connected_candidate, &replacement));
    assert(fake.disconnect_count == 2U);
    assert(candidates_equal(
        &fake.disconnected_candidates[1], &replacement));
    assert(fake.stop_calls == 0U);

    const unsigned deauthorize_before_queued_b = fake.deauthorize_calls;
    wallpaper_io_rebind_event_t queued_connected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_CONNECTED, &replacement);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &queued_connected, true, 105U);
    assert(fake.deauthorize_calls == deauthorize_before_queued_b);
    assert(fake.disconnect_count == 2U);

    fake.stop_status = WALLPAPER_IO_REBIND_STOP_BLOCKED;
    wallpaper_io_rebind_event_t replacement_disconnected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_DISCONNECTED, &replacement);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &replacement_disconnected, true, 106U);
    assert(fake.stop_acknowledge_count == 2U);
    assert(candidates_equal(
        &fake.stop_acknowledged_candidates[1], &replacement));
    assert(!worker.connected);
    assert(fake.stop_calls == 0U);

    fake.stop_status = WALLPAPER_IO_REBIND_STOP_QUIESCENT;
    wallpaper_io_rebind_worker_poll(&worker, 107U);
    assert(fake.stop_calls == 1U);
    assert(wallpaper_io_rebind_worker_teardown_complete(&worker));
}

static void test_radio_stop_precedes_queued_connected_and_drains_exactly(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false, &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 11U));

    wallpaper_rebind_candidate_t raced = DISTINCT_CANDIDATE;
    ++raced.connection_incarnation;
    ++raced.connection_handle;
    raced.peer = OLD_OWNER;
    fake.stop_status = WALLPAPER_IO_REBIND_STOP_RECONNECT;
    fake.stop_replacement_candidate = raced;

    assert(!wallpaper_io_rebind_worker_radio_stop(&worker));
    assert(fake.begin_stop_calls == 1U);
    assert(fake.stop_calls == 0U);
    assert(!wallpaper_io_rebind_worker_teardown_complete(&worker));

    wallpaper_io_rebind_worker_poll(&worker, 101U);
    assert(fake.stop_status_query_count == 1U);
    assert(!fake.stop_status_candidate_valid[0]);
    assert(fake.disconnect_count == 1U);
    assert(candidates_equal(
        &fake.disconnected_candidates[0], &raced));
    assert(fake.stop_calls == 0U);

    wallpaper_io_rebind_event_t queued_connected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_CONNECTED, &raced);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &queued_connected, true, 102U);
    assert(fake.disconnect_count == 1U);

    fake.stop_status = WALLPAPER_IO_REBIND_STOP_BLOCKED;
    wallpaper_io_rebind_event_t disconnected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_DISCONNECTED, &raced);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &disconnected, true, 103U);
    assert(fake.stop_acknowledge_count == 1U);
    assert(candidates_equal(
        &fake.stop_acknowledged_candidates[0], &raced));
    assert(fake.stop_calls == 0U);

    fake.stop_status = WALLPAPER_IO_REBIND_STOP_QUIESCENT;
    wallpaper_io_rebind_worker_poll(&worker, 104U);
    assert(fake.stop_status_query_count == 2U);
    assert(fake.stop_status_candidate_valid[1]);
    assert(candidates_equal(
        &fake.stop_status_candidates[1], &raced));
    assert(fake.stop_calls == 1U);
    assert(wallpaper_io_rebind_worker_teardown_complete(&worker));
}

static void test_begin_stop_failure_retries_without_final_stop(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false, &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 11U));
    fake.begin_stop_succeeds = false;

    assert(!wallpaper_io_rebind_worker_radio_stop(&worker));
    assert(fake.begin_stop_calls == 1U);
    assert(fake.stop_calls == 0U);
    wallpaper_io_rebind_worker_poll(&worker, 101U);
    assert(fake.begin_stop_calls == 2U);
    assert(fake.stop_status_query_count == 0U);
    assert(fake.stop_calls == 0U);

    fake.begin_stop_succeeds = true;
    fake.stop_status = WALLPAPER_IO_REBIND_STOP_QUIESCENT;
    wallpaper_io_rebind_worker_poll(&worker, 102U);
    assert(fake.begin_stop_calls == 3U);
    assert(fake.stop_status_query_count == 1U);
    assert(fake.stop_calls == 1U);
    assert(wallpaper_io_rebind_worker_teardown_complete(&worker));
}

static void test_final_stop_failure_retains_teardown_ownership(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false,
        &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 11U));
    fake.stop_status = WALLPAPER_IO_REBIND_STOP_QUIESCENT;
    fake.stop_succeeds = false;

    assert(!wallpaper_io_rebind_worker_radio_stop(&worker));
    wallpaper_io_rebind_worker_poll(&worker, 101U);
    assert(fake.stop_calls == 1U);
    assert(worker.advertising_requested);
    assert(worker.transport_session_owned);
    assert(!wallpaper_io_rebind_worker_teardown_complete(&worker));
    wallpaper_io_rebind_worker_poll(&worker, 102U);
    assert(fake.stop_calls == 2U);
    assert(worker.advertising_requested);
    assert(!wallpaper_io_rebind_worker_teardown_complete(&worker));

    fake.stop_succeeds = true;
    wallpaper_io_rebind_worker_poll(&worker, 103U);
    assert(fake.stop_calls == 3U);
    assert(!worker.advertising_requested);
    assert(!worker.transport_session_owned);
    assert(wallpaper_io_rebind_worker_teardown_complete(&worker));
}

static void test_persistent_resume_failure_still_releases_worker(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false, &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 11U));
    wallpaper_io_rebind_event_t connected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_CONNECTED, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &connected, true, 100U);

    wallpaper_io_rebind_event_t disconnected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_DISCONNECTED, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &disconnected, true, 101U);
    assert(worker.recovery_blocked);
    assert(fake.stop_calls == 0U);

    fake.recovery_released = true;
    fake.advertising_status = WALLPAPER_BLE_ADVERTISING_FAILED;
    wallpaper_io_rebind_worker_poll(&worker, 102U);
    assert(fake.release_query_count == 1U);
    assert(!worker.recovery_blocked);
    assert(worker.teardown_requested);
    assert(worker.advertising_requested);
    assert(fake.begin_stop_calls == 1U);
    assert(fake.stop_calls == 0U);
    assert(fake.ui_statuses[fake.ui_count - 1U].state ==
           WALLPAPER_REBIND_STATE_ERROR);
    assert(fake.ui_statuses[fake.ui_count - 1U].error ==
           WALLPAPER_REBIND_ERROR_INTERNAL);
    fake.stop_status = WALLPAPER_IO_REBIND_STOP_QUIESCENT;
    wallpaper_io_rebind_worker_poll(&worker, 103U);
    assert(fake.stop_calls == 1U);
    assert(!worker.advertising_requested);
    assert(wallpaper_io_rebind_worker_teardown_complete(&worker));
}

static void test_queue_full_preserves_exact_disconnect_after_fifo(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false, &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 11U));
    wallpaper_io_rebind_event_t connected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_CONNECTED, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &connected, true, 100U);
    assert(!wallpaper_io_rebind_worker_radio_stop(&worker));

    worker_transport_queue_fake_t queue = {0};
    for (size_t index = 0U;
         index < WORKER_TRANSPORT_QUEUE_DEPTH; ++index) {
        wallpaper_rebind_candidate_t old_candidate = DISTINCT_CANDIDATE;
        old_candidate.connection_handle = (uint16_t)(100U + index);
        wallpaper_io_rebind_event_t old_event = worker_event(
            WALLPAPER_IO_REBIND_EVENT_FRAME, &old_candidate);
        assert(worker_transport_queue_send(&queue, &old_event));
    }
    wallpaper_io_rebind_event_t disconnected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_DISCONNECTED, &DISTINCT_CANDIDATE);
    worker_transport_queue_hold_disconnect(&queue, &disconnected);
    assert(queue.overflow);
    assert(!queue.pending_disconnect_delivered);

    wallpaper_io_rebind_event_t taken;
    for (size_t index = 0U;
         index < WORKER_TRANSPORT_QUEUE_DEPTH; ++index) {
        assert(worker_transport_queue_take(&queue, &taken));
        assert(taken.type == WALLPAPER_IO_REBIND_EVENT_FRAME);
        assert(taken.candidate.connection_handle ==
               (uint16_t)(100U + index));
    }
    assert(worker_transport_queue_take(&queue, &taken));
    assert(taken.type == WALLPAPER_IO_REBIND_EVENT_DISCONNECTED);
    assert(candidates_equal(&taken.candidate, &DISTINCT_CANDIDATE));
    wallpaper_io_rebind_worker_handle_event(
        &worker, &taken, true, 101U);
    queue.pending_disconnect_valid = false;
    assert(fake.acknowledge_count == 0U);
    assert(fake.stop_acknowledge_count == 1U);
    assert(worker.recovery_blocked);
    assert(fake.stop_calls == 0U);

    fake.stop_status = WALLPAPER_IO_REBIND_STOP_QUIESCENT;
    wallpaper_io_rebind_worker_poll(&worker, 102U);
    assert(!worker.recovery_blocked);
    assert(fake.stop_calls == 1U);
    assert(wallpaper_io_rebind_worker_teardown_complete(&worker));

    assert(worker_transport_queue_take(&queue, &taken));
    assert(taken.type == WALLPAPER_IO_REBIND_EVENT_BUSY);
    assert(!worker_transport_queue_take(&queue, &taken));
}

static void run_held_disconnect_backlog_case(
    bool replacement_present, bool expect_terminal_ui,
    uint64_t disconnect_time_ms,
    wallpaper_rebind_state_t expected_state)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, false, &DISTINCT_CANDIDATE);
    assert(wallpaper_io_rebind_worker_reconcile_boot(&worker));
    assert(wallpaper_io_rebind_worker_radio_start(&worker, 11U));
    wallpaper_io_rebind_event_t connected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_CONNECTED, &DISTINCT_CANDIDATE);
    wallpaper_io_rebind_worker_handle_event(
        &worker, &connected, true, 0U);
    arm_worker(&worker, &fake, &DISTINCT_CANDIDATE, 0U);

    worker_transport_queue_fake_t queue = {0};
    for (size_t index = 0U;
         index < WORKER_TRANSPORT_QUEUE_DEPTH; ++index) {
        wallpaper_rebind_candidate_t stale_candidate =
            DISTINCT_CANDIDATE;
        stale_candidate.connection_handle =
            (uint16_t)(200U + index);
        const wallpaper_io_rebind_event_t stale = worker_event(
            WALLPAPER_IO_REBIND_EVENT_FRAME, &stale_candidate);
        assert(worker_transport_queue_send(&queue, &stale));
    }
    wallpaper_io_rebind_event_t disconnected = worker_event(
        WALLPAPER_IO_REBIND_EVENT_DISCONNECTED,
        &DISTINCT_CANDIDATE);
    disconnected.occurred_at_ms = disconnect_time_ms;
    disconnected.occurred_at_valid = true;
    worker_transport_queue_hold_disconnect(&queue, &disconnected);
    assert(queue.pending_disconnect_valid);
    assert(!queue.pending_disconnect_delivered);

    fake.held_candidate_valid = true;
    fake.held_candidate = DISTINCT_CANDIDATE;
    fake.candidate_current = replacement_present;
    if (replacement_present) {
        fake.current_candidate = DISTINCT_CANDIDATE;
        ++fake.current_candidate.connection_incarnation;
        ++fake.current_candidate.connection_handle;
        fake.current_candidate.peer = OLD_OWNER;
    }

    const size_t ui_before_disconnect = fake.ui_count;
    const size_t status_before_disconnect = fake.publish_count;
    wallpaper_io_rebind_event_t taken;
    for (size_t index = 0U;
         index < WORKER_TRANSPORT_QUEUE_DEPTH; ++index) {
        assert(worker_transport_queue_take(&queue, &taken));
        assert(taken.type == WALLPAPER_IO_REBIND_EVENT_FRAME);
    }
    assert(worker_transport_queue_take(&queue, &taken));
    assert(taken.type == WALLPAPER_IO_REBIND_EVENT_DISCONNECTED);
    assert(candidates_equal(&taken.candidate, &DISTINCT_CANDIDATE));
    assert(taken.occurred_at_valid);
    assert(taken.occurred_at_ms == disconnect_time_ms);
    /*
     * The callback happened at 29999/30000 ms, but the worker only consumes
     * the held event later.  Cancellation vs expiration follows occurrence
     * time rather than the delayed queue-consumption time.
     */
    wallpaper_io_rebind_worker_handle_event(
        &worker, &taken, true, 35000U);

    assert(!service_fixture.service.session.active);
    assert(fake.publish_count == status_before_disconnect + 1U);
    assert(fake.published_statuses[status_before_disconnect].state ==
           expected_state);
    assert(fake.acknowledge_count == 1U);
    if (expect_terminal_ui) {
        assert(fake.ui_count == ui_before_disconnect + 1U);
        assert(fake.ui_rebind_states[ui_before_disconnect] ==
               WALLPAPER_IO_REBIND_UI_TERMINAL);
        assert(fake.ui_statuses[ui_before_disconnect].state ==
               expected_state);
    } else {
        assert(fake.ui_count == ui_before_disconnect);
    }
}

static void test_held_disconnect_before_deadline_cancels(void)
{
    run_held_disconnect_backlog_case(
        false, true, 29999U, WALLPAPER_REBIND_STATE_CANCELED);
}

static void test_held_disconnect_at_deadline_expires(void)
{
    run_held_disconnect_backlog_case(
        false, true, 30000U, WALLPAPER_REBIND_STATE_EXPIRED);
}

static void test_held_disconnect_replacement_suppresses_stale_terminal_ui(void)
{
    run_held_disconnect_backlog_case(
        true, false, 30000U, WALLPAPER_REBIND_STATE_EXPIRED);
}

static void test_worker_factory_reset_clears_owner_journal_and_all_bonds(void)
{
    fixture_t service_fixture;
    worker_fake_t fake;
    wallpaper_io_rebind_worker_t worker;
    initialize_worker_fixture(
        &service_fixture, &fake, &worker, true, &SAME_CANDIDATE);
    wallpaper_rebind_journal_record_t record =
        journal_record(OLD_OWNER, 0U);
    persist_journal_record(&service_fixture, &record);
    worker.radio_start_failure_pending = true;

    assert(wallpaper_io_rebind_worker_factory_reset(&worker));
    assert(!wallpaper_owner_store_has_owner(&service_fixture.owners));
    assert(!service_fixture.fake.journal.present);
    assert(!service_fixture.fake.old_bond_exists);
    assert(!service_fixture.fake.candidate_bond_live);
    assert(!service_fixture.fake.reconciled_owner_present);
    assert(!worker.connected);
    assert(!worker.advertising_requested);
    assert(!worker.radio_start_failure_pending);
}

int main(void)
{
    test_worker_transport_cleanup_retries_across_ticks();
    test_shutdown_exit_waits_for_transport_maintenance();
    test_boot_precedes_value_only_advertising_and_deferred_is_accepted();
    test_existing_owner_allows_idle_rebind_but_transfer_is_busy();
    test_local_cancel_publishes_terminal_and_disconnects_candidate();
    test_raced_orphan_start_is_cleanup_only_and_never_opens_value_session();
    test_raced_orphan_cleanup_retains_epoch_until_terminal_drains();
    test_radio_start_command_rejection_preserves_outer_and_old_session();
    test_radio_start_revalidates_between_entry_and_advertising();
    test_successful_radio_start_publishes_after_outer_epoch_commit();
    test_failed_radio_start_publishes_with_current_command_epoch();
    test_stale_radio_start_compensates_each_outer_commit_boundary();
    test_boot_recovery_failure_disables_advertising();
    test_prepared_durable_owner_boot_forward_uses_recovery_authorization();
    test_only_exact_durable_owner_connection_initiates_security();
    test_durable_owner_security_failure_deauthorizes_and_disconnects_exact();
    test_same_identity_lost_bond_request_preempts_auth_failure_disconnect();
    test_decode_before_uniform_rng_and_exact_publication_completion();
    test_value_only_ui_tracks_exact_pairing_and_terminal();
    test_publication_race_does_not_expose_stale_passkey();
    test_pairing_marker_does_not_leak_from_stale_a_to_b();
    test_pairing_marker_migrates_only_with_accepted_identity();
    test_same_identity_repeat_readiness_follows_durable_old_bond_delete();
    test_failed_publication_and_repeat_readiness_roll_back();
    test_stale_events_and_polling_fail_closed();
    test_identity_fifo_success_aborts_staging_and_uses_result_stamp();
    test_exact_disconnect_cleanup_ack_and_stale_or_acknowledged_rejection();
    test_unowned_callback_busy_is_internal_and_disconnects_after_publish();
    test_callback_busy_during_armed_cleanup_retains_internal_ui();
    test_busy_ui_rechecks_candidate_after_status_and_recovery();
    test_matching_cancel_and_a_to_b_publication_race_fail_closed();
    test_cleanup_failure_retains_fault_but_allows_fail_closed_shutdown();
    test_fault_before_stop_retries_exact_stop_only_recovery();
    test_fault_stop_reconnect_advances_exact_recovery_candidate();
    test_radio_stop_waits_for_disconnect_cleanup_before_completion();
    test_radio_stop_precedes_queued_connected_and_drains_exactly();
    test_begin_stop_failure_retries_without_final_stop();
    test_final_stop_failure_retains_teardown_ownership();
    test_persistent_resume_failure_still_releases_worker();
    test_queue_full_preserves_exact_disconnect_after_fifo();
    test_held_disconnect_before_deadline_cancels();
    test_held_disconnect_at_deadline_expires();
    test_held_disconnect_replacement_suppresses_stale_terminal_ui();
    test_worker_factory_reset_clears_owner_journal_and_all_bonds();
    puts("WALLPAPER_REBIND_WORKER_TESTS_OK");
    return 0;
}
