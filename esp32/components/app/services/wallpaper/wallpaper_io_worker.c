#ifdef WALLPAPER_IO_WORKER_HOST_TEST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "eebadge/storage.h"
#include "wallpaper_repository.h"
#include "wallpaper_transfer_service.h"
#ifdef WALLPAPER_IO_REBIND_WORKER_HOST_TEST
#include "wallpaper_ble_transport_readiness.h"
#include "wallpaper_rebind_protocol.h"
#include "wallpaper_rebind_service.h"
#endif
#else
#include "wallpaper_io_worker.h"

#include <inttypes.h>
#include <stddef.h>
#include <stdio.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "eebadge/storage_nvs_migration.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "wallpaper_ble_transport.h"
#include "wallpaper_io_auth_loss.h"
#include "wallpaper_io_worker_projection.h"
#include "wallpaper_io_radio_start.h"
#include "eebadge/wallpaper_animation.h"
#include "wallpaper_io_reset_guard.h"
#include "wallpaper_io_shutdown_guard.h"
#include "wallpaper_owner_store.h"
#include "wallpaper_protocol.h"
#include "wallpaper_rebind_protocol.h"
#include "wallpaper_rebind_service.h"
#include "wallpaper_repository.h"
#include "wallpaper_transfer_service.h"
#endif

#if !defined(WALLPAPER_IO_WORKER_HOST_TEST) || \
    defined(WALLPAPER_IO_REBIND_WORKER_HOST_TEST)
#ifdef WALLPAPER_IO_WORKER_HOST_TEST
#define WALLPAPER_REBIND_DIAG(...) ((void)0)
#else
#define WALLPAPER_REBIND_DIAG(...) \
    ESP_LOGI("wallpaper_rebind", __VA_ARGS__)
#endif

typedef int (*wallpaper_io_transport_deinit_fn)(void *ctx);

static int wallpaper_io_transport_cleanup_retry(
    bool *transport_initialized,
    wallpaper_io_transport_deinit_fn deinit_transport,
    void *ctx)
{
    if (transport_initialized == NULL || deinit_transport == NULL) {
        return -1;
    }
    if (!*transport_initialized) {
        return 0;
    }
    const int error = deinit_transport(ctx);
    if (error != 0) {
        return error;
    }
    *transport_initialized = false;
    return 0;
}
#endif

typedef bool (*wallpaper_io_animation_item_fn)(void *ctx, uint32_t item_id);

typedef struct {
    uint32_t item_id;
    uint32_t request_sequence;
    bool allowed;
} wallpaper_io_playback_gate_t;

static bool wallpaper_io_playback_start(
    wallpaper_transfer_service_t *transfer,
    wallpaper_io_animation_item_fn item_is_available, void *item_ctx,
    uint32_t item_id, uint32_t request_sequence,
    wallpaper_io_playback_gate_t *gate)
{
    if (transfer == NULL || item_is_available == NULL || gate == NULL) {
        return false;
    }
    wallpaper_transfer_service_set_playback_active(transfer, false);
    const bool allowed = !transfer->staging_live &&
        item_is_available(item_ctx, item_id);
    if (allowed) {
        wallpaper_transfer_service_set_playback_active(transfer, true);
    }
    *gate = (wallpaper_io_playback_gate_t){
        .item_id = item_id,
        .request_sequence = request_sequence,
        .allowed = allowed,
    };
    return true;
}

static void wallpaper_io_playback_stop(
    wallpaper_transfer_service_t *transfer)
{
    wallpaper_transfer_service_set_playback_active(transfer, false);
}

static void wallpaper_io_playback_gate_delivery_complete(
    wallpaper_transfer_service_t *transfer,
    const wallpaper_io_playback_gate_t *gate, bool delivered)
{
    if (transfer != NULL && gate != NULL && gate->allowed && !delivered) {
        wallpaper_io_playback_stop(transfer);
    }
}

typedef enum {
    WALLPAPER_IO_STORAGE_SCOPE_CATALOG = 0,
    WALLPAPER_IO_STORAGE_SCOPE_PLAYBACK,
    WALLPAPER_IO_STORAGE_SCOPE_UPLOAD,
} wallpaper_io_storage_scope_t;

/*
 * Catalog projection and committed-blob playback are read paths.  Upload
 * capacity is deliberately a separate gate so a fragmented filesystem can
 * fail closed without making the Wallpaper page itself unavailable.
 */
static bool wallpaper_io_storage_gate_allows(
    wallpaper_io_storage_scope_t scope, bool upload_storage_ready)
{
    return scope != WALLPAPER_IO_STORAGE_SCOPE_UPLOAD ||
           upload_storage_ready;
}

static bool wallpaper_io_conservative_upload_capacity(
    uint64_t total_bytes, uint64_t used_bytes, uint64_t required_bytes)
{
    /* SPIFFS documents reliable utilization at about 75% of the partition. */
    const uint64_t reliable_bytes = total_bytes - total_bytes / 4U;
    return used_bytes <= reliable_bytes &&
           required_bytes <= reliable_bytes - used_bytes;
}

static uint32_t wallpaper_io_transfer_total_bytes(
    const wallpaper_transfer_service_t *transfer,
    const wallpaper_status_frame_t *status)
{
    if (transfer == NULL || status == NULL || !transfer->staging_live ||
        (status->state != WALLPAPER_STATE_RECEIVING &&
         status->state != WALLPAPER_STATE_VERIFYING)) {
        return 0U;
    }
    return transfer->metadata.total_length;
}

static void wallpaper_io_playback_close(
    wallpaper_transfer_service_t *transfer)
{
    (void)transfer;
}

static void wallpaper_io_playback_radio_stop(
    wallpaper_transfer_service_t *transfer)
{
    (void)transfer;
}

static void wallpaper_io_playback_session_replace(
    wallpaper_transfer_service_t *transfer)
{
    (void)transfer;
}

static void wallpaper_io_playback_teardown(
    wallpaper_transfer_service_t *transfer)
{
    wallpaper_io_playback_stop(transfer);
}

typedef void *(*wallpaper_io_allocate_fn)(
    void *ctx, size_t bytes, bool psram);
typedef void (*wallpaper_io_release_fn)(
    void *ctx, void *memory, bool psram);
typedef wallpaper_animation_status_t (*wallpaper_io_validate_fn)(
    const wallpaper_animation_source_t *source, uint8_t *work_buffer,
    size_t work_buffer_length, uint8_t *scratch, size_t scratch_length,
    uint16_t *validated_frame_count);

#define WALLPAPER_IO_VALIDATION_CACHE_BYTES (64U * 1024U)

typedef struct {
    const wallpaper_animation_source_t *upstream;
    uint8_t *cache;
    size_t capacity;
    uint32_t offset;
    size_t length;
} wallpaper_io_validation_reader_t;

static size_t wallpaper_io_validation_read_at(
    void *ctx, uint32_t offset, uint8_t *bytes, size_t length)
{
    wallpaper_io_validation_reader_t *reader = ctx;
    if (reader == NULL || reader->upstream == NULL ||
        reader->upstream->read_at == NULL || reader->cache == NULL ||
        reader->capacity == 0U || bytes == NULL ||
        offset > reader->upstream->length ||
        length > (size_t)(reader->upstream->length - offset)) {
        return 0U;
    }
    size_t copied = 0U;
    while (copied < length) {
        const uint32_t cursor = offset + (uint32_t)copied;
        if (reader->length == 0U || cursor < reader->offset ||
            cursor >= reader->offset + reader->length) {
            reader->offset = cursor;
            reader->length = reader->upstream->length - cursor;
            if (reader->length > reader->capacity) {
                reader->length = reader->capacity;
            }
            if (reader->upstream->read_at(
                    reader->upstream->ctx, reader->offset,
                    reader->cache, reader->length) != reader->length) {
                reader->length = 0U;
                return copied;
            }
        }
        const size_t cache_index = (size_t)(cursor - reader->offset);
        size_t available = reader->length - cache_index;
        if (available > length - copied) {
            available = length - copied;
        }
        memcpy(bytes + copied, reader->cache + cache_index, available);
        copied += available;
    }
    return copied;
}

static wallpaper_media_validation_result_t wallpaper_io_validate_animation(
    const wallpaper_commit_metadata_t *metadata,
    const wallpaper_animation_source_t *source,
    wallpaper_io_allocate_fn allocate, wallpaper_io_release_fn release,
    void *allocation_ctx, wallpaper_io_validate_fn validate)
{
    if (metadata == NULL || source == NULL || allocate == NULL ||
        release == NULL || validate == NULL ||
        metadata->media_kind != WALLPAPER_PROTOCOL_MEDIA_ANIMATION) {
        return WALLPAPER_MEDIA_INTERNAL;
    }
    uint8_t *work_buffer = allocate(
        allocation_ctx,
        WALLPAPER_ANIMATION_FRAME_BYTES +
            WALLPAPER_IO_VALIDATION_CACHE_BYTES,
        true);
    if (work_buffer == NULL) {
        return WALLPAPER_MEDIA_RESOURCE_LIMIT;
    }
    uint8_t *scratch = allocate(
        allocation_ctx, WALLPAPER_ANIMATION_TILE_SCRATCH_BYTES, false);
    if (scratch == NULL) {
        release(allocation_ctx, work_buffer, true);
        return WALLPAPER_MEDIA_RESOURCE_LIMIT;
    }
    uint16_t validated_frame_count = 0U;
    wallpaper_io_validation_reader_t reader = {
        .upstream = source,
        .cache = work_buffer + WALLPAPER_ANIMATION_FRAME_BYTES,
        .capacity = WALLPAPER_IO_VALIDATION_CACHE_BYTES,
    };
    const wallpaper_animation_source_t buffered_source = {
        .read_at = wallpaper_io_validation_read_at,
        .ctx = &reader,
        .length = source->length,
    };
    const wallpaper_animation_status_t status = validate(
        &buffered_source, work_buffer, WALLPAPER_ANIMATION_FRAME_BYTES, scratch,
        WALLPAPER_ANIMATION_TILE_SCRATCH_BYTES, &validated_frame_count);
    release(allocation_ctx, scratch, false);
    release(allocation_ctx, work_buffer, true);
    if (status == WALLPAPER_ANIMATION_OK) {
        return validated_frame_count == metadata->frame_count
                   ? WALLPAPER_MEDIA_VALID
                   : WALLPAPER_MEDIA_INVALID;
    }
    if (status == WALLPAPER_ANIMATION_READ_FAILED) {
        return WALLPAPER_MEDIA_IO;
    }
    if (status == WALLPAPER_ANIMATION_INVALID_ARGUMENT) {
        return WALLPAPER_MEDIA_INTERNAL;
    }
    return WALLPAPER_MEDIA_INVALID;
}

typedef bool (*wallpaper_io_commit_static_fn)(
    void *ctx, const wallpaper_commit_metadata_t *metadata,
    uint32_t *item_id);
typedef bool (*wallpaper_io_commit_media_fn)(
    void *ctx, const wallpaper_commit_metadata_t *metadata,
    const wallpaper_repository_media_t *media, uint32_t *item_id);

static bool wallpaper_io_commit_verified_media(
    const wallpaper_commit_metadata_t *metadata, void *ctx,
    wallpaper_io_commit_static_fn commit_static,
    wallpaper_io_commit_media_fn commit_media, uint32_t *item_id)
{
    if (metadata == NULL || item_id == NULL || commit_static == NULL ||
        commit_media == NULL) {
        return false;
    }
    if (metadata->media_kind != WALLPAPER_PROTOCOL_MEDIA_ANIMATION) {
        return commit_static(ctx, metadata, item_id);
    }
    const wallpaper_repository_media_t media = {
        .kind = WALLPAPER_MEDIA_ANIMATION,
        .package_version = metadata->package_version,
        .frame_count = metadata->frame_count,
        .duration_ticks = metadata->total_duration_ticks,
    };
    return commit_media(ctx, metadata, &media, item_id);
}

static wallpaper_error_code_t protocol_error(
    wallpaper_protocol_result_t error)
{
    if (error == WALLPAPER_PROTOCOL_UNSUPPORTED_VERSION) {
        return WALLPAPER_ERROR_UNSUPPORTED_VERSION;
    }
    if (error == WALLPAPER_PROTOCOL_INVALID_FORMAT ||
        error == WALLPAPER_PROTOCOL_INVALID_UTF8) {
        return WALLPAPER_ERROR_INVALID_FORMAT;
    }
    if (error == WALLPAPER_PROTOCOL_INVALID_OFFSET) {
        return WALLPAPER_ERROR_INVALID_OFFSET;
    }
    if (error == WALLPAPER_PROTOCOL_CRC_MISMATCH) {
        return WALLPAPER_ERROR_CHUNK_CRC_MISMATCH;
    }
    if (error == WALLPAPER_PROTOCOL_INVALID_ARGUMENT ||
        error == WALLPAPER_PROTOCOL_TRUNCATED ||
        error == WALLPAPER_PROTOCOL_INVALID_LENGTH ||
        error == WALLPAPER_PROTOCOL_INTEGER_OVERFLOW ||
        error == WALLPAPER_PROTOCOL_RESERVED_NONZERO) {
        return WALLPAPER_ERROR_INVALID_LENGTH;
    }
    return WALLPAPER_ERROR_INTERNAL;
}

static bool wallpaper_io_supported_protocol_version(uint8_t version)
{
    return version == WALLPAPER_PROTOCOL_VERSION_V1 ||
           version == WALLPAPER_PROTOCOL_VERSION_V2;
}

static wallpaper_status_frame_t wallpaper_io_local_error_status(
    const wallpaper_transfer_service_t *transfer,
    bool request_header_recognized,
    const wallpaper_frame_header_t *request_header,
    wallpaper_error_code_t error_code,
    uint16_t repository_count, uint16_t repository_capacity)
{
    uint8_t version = WALLPAPER_PROTOCOL_VERSION_V1;
    uint32_t transfer_id = 0U;
    uint32_t next_offset = 0U;
    if (transfer != NULL) {
        if (transfer->wallpaper_open &&
            wallpaper_io_supported_protocol_version(
                transfer->negotiated_protocol_version)) {
            version = transfer->negotiated_protocol_version;
        }
        if (transfer->staging_live) {
            transfer_id = transfer->transfer_id;
            next_offset = transfer->next_offset;
        }
    }
    if (request_header_recognized && request_header != NULL) {
        transfer_id = request_header->transfer_id;
        if ((transfer == NULL || !transfer->wallpaper_open) &&
            wallpaper_io_supported_protocol_version(
                request_header->version)) {
            version = request_header->version;
        }
    }
    return (wallpaper_status_frame_t){
        .version = version,
        .opcode = WALLPAPER_OP_ERROR,
        .transfer_id = transfer_id,
        .state = WALLPAPER_STATE_ERROR,
        .error_code = error_code,
        .next_offset = next_offset,
        .repository_count = repository_count,
        .repository_capacity = repository_capacity,
    };
}

static wallpaper_status_frame_t wallpaper_io_decoder_error_status(
    const wallpaper_transfer_service_t *transfer,
    bool wire_header_recognized,
    const wallpaper_frame_header_t *wire_header,
    wallpaper_protocol_result_t decode,
    uint16_t repository_count, uint16_t repository_capacity)
{
    wallpaper_status_frame_t status = wallpaper_io_local_error_status(
        transfer, wire_header_recognized, wire_header,
        protocol_error(decode), repository_count,
        repository_capacity);
    if (wire_header_recognized && wire_header != NULL &&
        transfer != NULL && transfer->wallpaper_open &&
        wallpaper_io_supported_protocol_version(
            transfer->negotiated_protocol_version) &&
        wire_header->version !=
            transfer->negotiated_protocol_version) {
        status.error_code = WALLPAPER_ERROR_UNSUPPORTED_VERSION;
    }
    return status;
}

static wallpaper_status_frame_t wallpaper_io_ready_status(
    const wallpaper_transfer_service_t *transfer,
    bool negotiated_session,
    uint16_t repository_count, uint16_t repository_capacity)
{
    uint8_t version = WALLPAPER_PROTOCOL_VERSION_V1;
    if (negotiated_session && transfer != NULL &&
        transfer->wallpaper_open &&
        wallpaper_io_supported_protocol_version(
            transfer->negotiated_protocol_version)) {
        version = transfer->negotiated_protocol_version;
    }
    return (wallpaper_status_frame_t){
        .version = version,
        .opcode = WALLPAPER_OP_READY,
        .state = WALLPAPER_STATE_IDLE,
        .repository_count = repository_count,
        .repository_capacity = repository_capacity,
    };
}

static bool wallpaper_io_transfer_cleanup_requires_refresh(
    bool staging_was_live,
    const wallpaper_transfer_service_t *transfer,
    const wallpaper_status_frame_t *status)
{
    return transfer != NULL && status != NULL &&
        ((staging_was_live && !transfer->staging_live) ||
         status->error_code == WALLPAPER_ERROR_TIMEOUT ||
         (status->opcode == WALLPAPER_OP_ABORTED &&
          status->state == WALLPAPER_STATE_ABORTED &&
          status->error_code == WALLPAPER_ERROR_NONE));
}

#if !defined(WALLPAPER_IO_WORKER_HOST_TEST) || \
    defined(WALLPAPER_IO_REBIND_WORKER_HOST_TEST)

typedef enum {
    WALLPAPER_IO_REBIND_EVENT_CONNECTED = 0,
    WALLPAPER_IO_REBIND_EVENT_IDENTITY_RESOLVED,
    WALLPAPER_IO_REBIND_EVENT_SECURED,
    WALLPAPER_IO_REBIND_EVENT_DISCONNECTED,
    WALLPAPER_IO_REBIND_EVENT_PASSKEY_DISPLAYED,
    WALLPAPER_IO_REBIND_EVENT_FRAME,
    WALLPAPER_IO_REBIND_EVENT_BUSY,
} wallpaper_io_rebind_event_type_t;

typedef enum {
    WALLPAPER_IO_REBIND_UI_IDLE = 0,
    WALLPAPER_IO_REBIND_UI_ARMED = 1,
    WALLPAPER_IO_REBIND_UI_PAIRING = 2,
    WALLPAPER_IO_REBIND_UI_SUCCEEDED = 3,
    WALLPAPER_IO_REBIND_UI_TERMINAL = 4,
} wallpaper_io_rebind_ui_state_t;

typedef struct {
    bool valid;
    wallpaper_rebind_candidate_t candidate;
} wallpaper_io_rebind_candidate_marker_t;

typedef struct {
    wallpaper_io_rebind_event_type_t type;
    wallpaper_rebind_candidate_t candidate;
    wallpaper_owner_security_t security;
    uint64_t occurred_at_ms;
    bool occurred_at_valid;
    wallpaper_rebind_request_t request;
    wallpaper_rebind_error_t frame_error;
    bool admission_busy;
    uint8_t malformed_nonce[WALLPAPER_REBIND_NONCE_BYTES];
} wallpaper_io_rebind_event_t;

typedef enum {
    WALLPAPER_IO_REBIND_STOP_BLOCKED = 0,
    WALLPAPER_IO_REBIND_STOP_RECONNECT,
    WALLPAPER_IO_REBIND_STOP_QUIESCENT,
} wallpaper_io_rebind_stop_status_t;

typedef struct {
    wallpaper_ble_advertising_result_t (*start_advertising)(
        void *ctx, bool pairing_enabled, uint32_t passkey,
        uint64_t session_epoch);
    wallpaper_ble_advertising_result_t (*advertising_status)(void *ctx);
    bool (*stop_advertising)(void *ctx);
    bool (*begin_stop)(void *ctx, uint64_t session_epoch);
    void (*authorize_connection)(
        void *ctx, const wallpaper_rebind_candidate_t *candidate,
        bool authorized);
    bool (*initiate_security)(
        void *ctx, const wallpaper_rebind_candidate_t *candidate);
    bool (*mark_repeat_pairing_ready)(
        void *ctx, const wallpaper_rebind_candidate_t *candidate);
    bool (*publish_rebind_status)(
        void *ctx, const wallpaper_rebind_candidate_t *candidate,
        const uint8_t bytes[WALLPAPER_REBIND_STATUS_BYTES]);
    bool (*disconnect_candidate)(
        void *ctx, const wallpaper_rebind_candidate_t *candidate);
    bool (*acknowledge_disconnect)(
        void *ctx, const wallpaper_rebind_candidate_t *candidate);
    bool (*acknowledge_disconnect_for_stop)(
        void *ctx, const wallpaper_rebind_candidate_t *candidate);
    bool (*disconnect_recovery_released)(
        void *ctx, const wallpaper_rebind_candidate_t *candidate);
    wallpaper_io_rebind_stop_status_t (*disconnect_stop_status)(
        void *ctx, const wallpaper_rebind_candidate_t *candidate,
        wallpaper_rebind_candidate_t *replacement);
    void (*clear_candidate)(void *ctx);
    uint32_t (*random32)(void *ctx);
    bool (*candidate_is_current)(
        void *ctx, const wallpaper_rebind_candidate_t *candidate);
    bool (*rebind_request_pending)(
        void *ctx, const wallpaper_rebind_candidate_t *candidate);
    bool (*candidate_ui_is_eligible)(
        void *ctx, const wallpaper_rebind_candidate_t *candidate);
    void (*publish_ui)(
        void *ctx, const wallpaper_rebind_status_t *status,
        const char passkey[7],
        wallpaper_io_rebind_ui_state_t rebind_state);
    void *ctx;
} wallpaper_io_rebind_worker_ports_t;

typedef struct {
    wallpaper_rebind_service_t *service;
    wallpaper_owner_store_t *owners;
    wallpaper_io_rebind_worker_ports_t ports;
    wallpaper_rebind_candidate_t connected_candidate;
    wallpaper_rebind_candidate_t acknowledged_recovery_candidate;
    wallpaper_rebind_candidate_t fault_recovery_candidate;
    uint64_t active_session_epoch;
    bool connected;
    bool connected_owner;
    bool boot_reconciled;
    bool boot_ready;
    bool advertising_requested;
    bool transport_session_owned;
    bool teardown_requested;
    bool disconnect_requested;
    bool recovery_blocked;
    bool recovery_fault_latched;
    bool fault_recovery_candidate_valid;
    bool acknowledged_recovery_pending;
    bool acknowledged_recovery_for_stop;
    bool stop_begin_succeeded;
    bool transport_stop_quiescent;
    bool radio_start_failure_pending;
    bool failed_start_cleanup_pending;
    wallpaper_io_rebind_candidate_marker_t busy_terminal_marker;
    wallpaper_io_rebind_candidate_marker_t pairing_marker;
    wallpaper_io_rebind_candidate_marker_t disconnect_retry_marker;
} wallpaper_io_rebind_worker_t;

static bool wallpaper_io_rebind_identity_equal(
    wallpaper_owner_identity_t left, wallpaper_owner_identity_t right)
{
    return left.length != 0U && left.length == right.length &&
           left.length <= WALLPAPER_OWNER_ID_MAX_BYTES &&
           memcmp(left.bytes, right.bytes, left.length) == 0;
}

static bool wallpaper_io_rebind_candidate_equal(
    const wallpaper_rebind_candidate_t *left,
    const wallpaper_rebind_candidate_t *right)
{
    return left != NULL && right != NULL &&
           left->session_epoch == right->session_epoch &&
           left->connection_incarnation == right->connection_incarnation &&
           left->transport_generation == right->transport_generation &&
           left->connection_handle == right->connection_handle &&
           wallpaper_io_rebind_identity_equal(left->peer, right->peer);
}

static bool wallpaper_io_rebind_marker_matches(
    const wallpaper_io_rebind_candidate_marker_t *marker,
    const wallpaper_rebind_candidate_t *candidate)
{
    return marker != NULL && marker->valid &&
           wallpaper_io_rebind_candidate_equal(
               &marker->candidate, candidate);
}

static void wallpaper_io_rebind_clear_marker(
    wallpaper_io_rebind_candidate_marker_t *marker)
{
    if (marker != NULL) {
        memset(marker, 0, sizeof(*marker));
    }
}

static void wallpaper_io_rebind_clear_session_markers(
    wallpaper_io_rebind_worker_t *worker)
{
    if (worker == NULL) {
        return;
    }
    wallpaper_io_rebind_clear_marker(&worker->pairing_marker);
    wallpaper_io_rebind_clear_marker(&worker->busy_terminal_marker);
    wallpaper_io_rebind_clear_marker(&worker->disconnect_retry_marker);
}

static void wallpaper_io_rebind_request_disconnect(
    wallpaper_io_rebind_worker_t *worker,
    const wallpaper_rebind_candidate_t *candidate)
{
    if (worker == NULL || candidate == NULL ||
        worker->disconnect_requested) {
        return;
    }
    const bool accepted = worker->ports.disconnect_candidate(
        worker->ports.ctx, candidate);
    worker->disconnect_requested = accepted;
    if (accepted) {
        wallpaper_io_rebind_clear_marker(
            &worker->disconnect_retry_marker);
    } else {
        worker->disconnect_retry_marker.valid = true;
        worker->disconnect_retry_marker.candidate = *candidate;
    }
}

static bool wallpaper_io_rebind_ports_ready(
    const wallpaper_io_rebind_worker_ports_t *ports)
{
    return ports != NULL && ports->start_advertising != NULL &&
           ports->advertising_status != NULL &&
           ports->stop_advertising != NULL &&
           ports->begin_stop != NULL &&
           ports->authorize_connection != NULL &&
           ports->initiate_security != NULL &&
           ports->mark_repeat_pairing_ready != NULL &&
           ports->publish_rebind_status != NULL &&
           ports->disconnect_candidate != NULL &&
           ports->acknowledge_disconnect != NULL &&
           ports->acknowledge_disconnect_for_stop != NULL &&
           ports->disconnect_recovery_released != NULL &&
           ports->disconnect_stop_status != NULL &&
           ports->clear_candidate != NULL && ports->random32 != NULL &&
           ports->candidate_is_current != NULL &&
           ports->rebind_request_pending != NULL &&
           ports->candidate_ui_is_eligible != NULL &&
           ports->publish_ui != NULL;
}

static bool wallpaper_io_rebind_worker_init(
    wallpaper_io_rebind_worker_t *worker,
    wallpaper_rebind_service_t *service,
    wallpaper_owner_store_t *owners,
    const wallpaper_io_rebind_worker_ports_t *ports)
{
    if (worker == NULL || service == NULL || owners == NULL ||
        !wallpaper_io_rebind_ports_ready(ports)) {
        return false;
    }
    memset(worker, 0, sizeof(*worker));
    worker->service = service;
    worker->owners = owners;
    worker->ports = *ports;
    return true;
}

static uint32_t wallpaper_io_uniform_passkey(
    wallpaper_io_rebind_worker_t *worker)
{
    const uint32_t range = UINT32_C(1000000);
    const uint32_t threshold = (uint32_t)(0U - range) % range;
    uint32_t value;
    do {
        value = worker->ports.random32(worker->ports.ctx);
    } while (value < threshold);
    return value % range;
}

static bool wallpaper_io_request_needs_passkey(
    wallpaper_rebind_service_t *service,
    const wallpaper_rebind_request_t *request)
{
    if (service == NULL || request == NULL ||
        request->opcode != WALLPAPER_REBIND_OPCODE_REQUEST ||
        service->session.active ||
        service->session.identity_collision_pending ||
        service->pending_publication != 0U || service->deferred_terminal) {
        return false;
    }
    wallpaper_rebind_journal_record_t journal = {0};
    bool present = false;
    return wallpaper_rebind_journal_open(
               &service->journal_kv, &journal, &present) &&
           !present;
}

static bool wallpaper_io_rebind_ui_candidate_is_eligible(
    wallpaper_io_rebind_worker_t *worker,
    const wallpaper_rebind_status_t *status,
    const wallpaper_rebind_candidate_t *candidate)
{
    if (worker == NULL || status == NULL || candidate == NULL ||
        candidate->session_epoch != worker->active_session_epoch) {
        return false;
    }
    if (worker->connected &&
        !wallpaper_io_rebind_candidate_equal(
            &worker->connected_candidate, candidate)) {
        return false;
    }
    if (status->state == WALLPAPER_REBIND_STATE_EXPIRED ||
        status->state == WALLPAPER_REBIND_STATE_CANCELED ||
        status->state == WALLPAPER_REBIND_STATE_ERROR) {
        return worker->ports.candidate_ui_is_eligible(
            worker->ports.ctx, candidate);
    }
    return worker->ports.candidate_is_current(
        worker->ports.ctx, candidate);
}

static void wallpaper_io_rebind_publish_ui(
    wallpaper_io_rebind_worker_t *worker,
    const wallpaper_rebind_status_t *status, const char passkey[7],
    const wallpaper_rebind_candidate_t *candidate,
    bool begin_pairing)
{
    if (worker == NULL || status == NULL) {
        return;
    }
    if (status->state == WALLPAPER_REBIND_STATE_BUSY) {
        return;
    }
    if (candidate != NULL &&
        !wallpaper_io_rebind_ui_candidate_is_eligible(
            worker, status, candidate)) {
        return;
    }
    wallpaper_io_rebind_ui_state_t rebind_state;
    if (status->state == WALLPAPER_REBIND_STATE_IDLE) {
        rebind_state = WALLPAPER_IO_REBIND_UI_IDLE;
    } else if (status->state == WALLPAPER_REBIND_STATE_ARMED) {
        if (begin_pairing && candidate != NULL) {
            worker->pairing_marker.valid = true;
            worker->pairing_marker.candidate = *candidate;
        } else if (worker->pairing_marker.valid &&
                   !wallpaper_io_rebind_marker_matches(
                       &worker->pairing_marker, candidate)) {
            wallpaper_io_rebind_clear_marker(
                &worker->pairing_marker);
        }
        rebind_state = wallpaper_io_rebind_marker_matches(
                           &worker->pairing_marker, candidate)
            ? WALLPAPER_IO_REBIND_UI_PAIRING
            : WALLPAPER_IO_REBIND_UI_ARMED;
    } else if (status->state == WALLPAPER_REBIND_STATE_SUCCEEDED) {
        rebind_state = WALLPAPER_IO_REBIND_UI_SUCCEEDED;
    } else if (status->state == WALLPAPER_REBIND_STATE_EXPIRED ||
               status->state == WALLPAPER_REBIND_STATE_CANCELED ||
               status->state == WALLPAPER_REBIND_STATE_ERROR) {
        rebind_state = WALLPAPER_IO_REBIND_UI_TERMINAL;
    } else {
        return;
    }
    if (status->state != WALLPAPER_REBIND_STATE_ARMED &&
        wallpaper_io_rebind_marker_matches(
            &worker->pairing_marker, candidate)) {
        wallpaper_io_rebind_clear_marker(&worker->pairing_marker);
    }
    worker->ports.publish_ui(
        worker->ports.ctx, status, passkey, rebind_state);
}

static void wallpaper_io_rebind_acknowledge_recovery(
    wallpaper_io_rebind_worker_t *worker,
    const wallpaper_rebind_candidate_t *candidate)
{
    worker->recovery_blocked = true;
    worker->acknowledged_recovery_pending = false;
    worker->acknowledged_recovery_for_stop = false;
    worker->stop_begin_succeeded = false;
    worker->transport_stop_quiescent = false;
    memset(&worker->acknowledged_recovery_candidate, 0,
           sizeof(worker->acknowledged_recovery_candidate));
    const bool for_stop = worker->teardown_requested;
    const bool accepted = for_stop
        ? worker->ports.acknowledge_disconnect_for_stop(
              worker->ports.ctx, candidate)
        : worker->ports.acknowledge_disconnect(
              worker->ports.ctx, candidate);
    if (accepted) {
        worker->acknowledged_recovery_candidate = *candidate;
        worker->acknowledged_recovery_pending = true;
        worker->acknowledged_recovery_for_stop = for_stop;
    }
}

static bool wallpaper_io_rebind_acknowledge_fault_recovery_for_stop(
    wallpaper_io_rebind_worker_t *worker)
{
    if (worker == NULL || !worker->teardown_requested ||
        !worker->recovery_fault_latched ||
        !worker->fault_recovery_candidate_valid ||
        worker->acknowledged_recovery_pending) {
        return false;
    }
    if (!worker->ports.acknowledge_disconnect_for_stop(
            worker->ports.ctx,
            &worker->fault_recovery_candidate)) {
        return false;
    }
    worker->acknowledged_recovery_candidate =
        worker->fault_recovery_candidate;
    worker->acknowledged_recovery_pending = true;
    worker->acknowledged_recovery_for_stop = true;
    return true;
}

static void wallpaper_io_rebind_consume_result(
    wallpaper_io_rebind_worker_t *worker,
    wallpaper_rebind_result_t result, bool begin_pairing)
{
    if (worker == NULL || worker->service == NULL) {
        return;
    }
    if (result.authorize_candidate && result.candidate_ready &&
        worker->connected && wallpaper_io_rebind_candidate_equal(
                                 &worker->connected_candidate,
                                 &result.candidate)) {
        worker->connected_owner = true;
    }
    if (result.status_ready) {
        uint8_t bytes[WALLPAPER_REBIND_STATUS_BYTES];
        const bool published = result.candidate_ready &&
            wallpaper_rebind_encode_status(&result.status, bytes) &&
            worker->ports.publish_rebind_status(
                worker->ports.ctx, &result.candidate, bytes);
        WALLPAPER_REBIND_DIAG(
            "status state=%u error=%u token=%llu notify=%u active=%u "
            "pending=%u deferred=%u",
            (unsigned)result.status.state,
            (unsigned)result.status.error,
            (unsigned long long)result.status_token,
            published ? 1U : 0U,
            worker->service->session.active ? 1U : 0U,
            (unsigned)worker->service->pending_publication,
            worker->service->deferred_terminal ? 1U : 0U);
        wallpaper_rebind_result_t completed = {0};
        if (result.status_token != 0U) {
            completed = wallpaper_rebind_service_status_completed(
                worker->service, result.status_token, published);
        }
        wallpaper_io_rebind_consume_result(worker, completed, false);
        if (result.disconnect_recovery_ready && result.candidate_ready) {
            wallpaper_io_rebind_acknowledge_recovery(
                worker, &result.candidate);
        }
        return;
    }
    if (result.ui_ready && result.candidate_ready) {
        WALLPAPER_REBIND_DIAG(
            "ui state=%u error=%u begin_pairing=%u",
            (unsigned)result.status.state,
            (unsigned)result.status.error,
            begin_pairing ? 1U : 0U);
        wallpaper_io_rebind_publish_ui(
            worker, &result.status, result.passkey_text,
            &result.candidate, begin_pairing);
    }
    if (result.disconnect_after_notify && result.candidate_ready) {
        wallpaper_io_rebind_request_disconnect(
            worker, &result.candidate);
    }
    if (result.disconnect_recovery_ready && result.candidate_ready) {
        wallpaper_io_rebind_acknowledge_recovery(
            worker, &result.candidate);
    }
}

static bool wallpaper_io_rebind_worker_reconcile_boot(
    wallpaper_io_rebind_worker_t *worker)
{
    if (worker == NULL || worker->service == NULL) {
        return false;
    }
    worker->boot_reconciled = true;
    worker->boot_ready = wallpaper_rebind_service_reconcile_boot(
        worker->service);
    return worker->boot_ready;
}

typedef bool (*wallpaper_io_rebind_current_fn)(void *ctx);
typedef void (*wallpaper_io_rebind_before_advertising_fn)(void *ctx);

static bool wallpaper_io_rebind_always_current(void *ctx)
{
    (void)ctx;
    return true;
}

static void wallpaper_io_rebind_before_advertising_noop(void *ctx)
{
    (void)ctx;
}

static bool wallpaper_io_rebind_worker_radio_start_current(
    wallpaper_io_rebind_worker_t *worker, uint64_t session_epoch,
    wallpaper_io_rebind_current_fn is_current,
    wallpaper_io_rebind_before_advertising_fn before_advertising,
    void *current_ctx)
{
    if (worker != NULL) {
        worker->radio_start_failure_pending = false;
    }
    if (worker == NULL || session_epoch == 0U ||
        is_current == NULL || before_advertising == NULL ||
        !is_current(current_ctx) ||
        !worker->boot_reconciled ||
        worker->transport_session_owned ||
        worker->recovery_fault_latched) {
        return false;
    }
    if (!worker->boot_ready) {
        worker->radio_start_failure_pending = true;
        return false;
    }
    /*
     * This check and the controlled seam make the close-after-check race
     * deterministic in tests.  The final check after the seam is the one
     * immediately guarding the transport side effect.
     */
    if (!is_current(current_ctx)) {
        return false;
    }
    before_advertising(current_ctx);
    /* Revalidate immediately before the first transport side effect. */
    if (!is_current(current_ctx)) {
        return false;
    }
    worker->active_session_epoch = session_epoch;
    worker->failed_start_cleanup_pending = false;
    worker->teardown_requested = false;
    worker->disconnect_requested = false;
    worker->recovery_blocked = false;
    worker->fault_recovery_candidate_valid = false;
    worker->acknowledged_recovery_pending = false;
    worker->acknowledged_recovery_for_stop = false;
    memset(&worker->acknowledged_recovery_candidate, 0,
           sizeof(worker->acknowledged_recovery_candidate));
    memset(&worker->fault_recovery_candidate, 0,
           sizeof(worker->fault_recovery_candidate));
    wallpaper_io_rebind_clear_session_markers(worker);
    const wallpaper_ble_advertising_result_t result =
        worker->ports.start_advertising(
            worker->ports.ctx, false, 0U, session_epoch);
    if (result == WALLPAPER_BLE_ADVERTISING_CLEANUP_REQUIRED) {
        worker->advertising_requested = true;
        worker->transport_session_owned = true;
        worker->teardown_requested = true;
        worker->stop_begin_succeeded = false;
        worker->failed_start_cleanup_pending = true;
        worker->radio_start_failure_pending = true;
        return false;
    }
    if (result == WALLPAPER_BLE_ADVERTISING_FAILED) {
        worker->active_session_epoch = 0U;
        worker->radio_start_failure_pending = true;
        return false;
    }
    worker->advertising_requested = true;
    worker->transport_session_owned = true;
    return true;
}

static void wallpaper_io_rebind_publish_advertising_ui(
    wallpaper_io_rebind_worker_t *worker)
{
    const wallpaper_rebind_status_t advertising = {
        .state = WALLPAPER_REBIND_STATE_IDLE,
        .error = WALLPAPER_REBIND_ERROR_NONE,
    };
    wallpaper_io_rebind_publish_ui(
        worker, &advertising, NULL, NULL, false);
}

static void wallpaper_io_rebind_publish_start_failure_ui(
    wallpaper_io_rebind_worker_t *worker)
{
    const wallpaper_rebind_status_t failure = {
        .state = WALLPAPER_REBIND_STATE_ERROR,
        .error = WALLPAPER_REBIND_ERROR_INTERNAL,
    };
    wallpaper_io_rebind_publish_ui(
        worker, &failure, NULL, NULL, false);
    worker->radio_start_failure_pending = false;
}

static bool wallpaper_io_rebind_worker_radio_start(
    wallpaper_io_rebind_worker_t *worker, uint64_t session_epoch)
{
    const bool started = wallpaper_io_rebind_worker_radio_start_current(
        worker, session_epoch, wallpaper_io_rebind_always_current,
        wallpaper_io_rebind_before_advertising_noop, NULL);
    if (started) {
        wallpaper_io_rebind_publish_advertising_ui(worker);
    } else if (worker != NULL && worker->radio_start_failure_pending) {
        wallpaper_io_rebind_publish_start_failure_ui(worker);
    }
    return started;
}

typedef bool (*wallpaper_io_rebind_publish_idle_fn)(void *ctx);

static bool wallpaper_io_rebind_worker_radio_stop(
    wallpaper_io_rebind_worker_t *worker);

static bool wallpaper_io_rebind_handle_radio_start(
    wallpaper_io_rebind_worker_t *rebind_worker,
    wallpaper_transfer_service_t *transfer,
    uint64_t *outer_session_epoch,
    uint64_t session_epoch,
    wallpaper_io_rebind_current_fn is_current,
    wallpaper_io_rebind_before_advertising_fn before_advertising,
    void *current_ctx,
    wallpaper_io_rebind_publish_idle_fn publish_idle,
    void *publish_ctx)
{
    if (transfer == NULL || outer_session_epoch == NULL ||
        is_current == NULL || publish_idle == NULL) {
        return false;
    }
    const uint64_t previous_outer_session_epoch =
        *outer_session_epoch;
    if (!wallpaper_io_rebind_worker_radio_start_current(
            rebind_worker, session_epoch, is_current,
            before_advertising, current_ctx)) {
        if (rebind_worker != NULL &&
            rebind_worker->radio_start_failure_pending) {
            if (is_current(current_ctx)) {
                *outer_session_epoch = session_epoch;
                wallpaper_io_rebind_publish_start_failure_ui(
                    rebind_worker);
                *outer_session_epoch = previous_outer_session_epoch;
            } else {
                rebind_worker->radio_start_failure_pending = false;
            }
        }
        return false;
    }
    const bool previous_playback_active = transfer->playback_active;
    const bool previous_wallpaper_open = transfer->wallpaper_open;
    const uint8_t previous_protocol_version =
        transfer->negotiated_protocol_version;
    if (!is_current(current_ctx)) {
        goto stale_after_advertising;
    }
    wallpaper_io_playback_session_replace(transfer);
    if (!is_current(current_ctx)) {
        goto stale_after_advertising;
    }
    *outer_session_epoch = session_epoch;
    if (!is_current(current_ctx)) {
        goto stale_after_advertising;
    }
    wallpaper_transfer_service_open(transfer);
    if (!is_current(current_ctx)) {
        goto stale_after_advertising;
    }
    /* The production UI fence is valid only after the outer epoch commits. */
    wallpaper_io_rebind_publish_advertising_ui(rebind_worker);
    /* Status delivery is best-effort and does not own transaction state. */
    (void)publish_idle(publish_ctx);
    return true;

stale_after_advertising:
    transfer->playback_active = previous_playback_active;
    transfer->wallpaper_open = previous_wallpaper_open;
    transfer->negotiated_protocol_version = previous_protocol_version;
    *outer_session_epoch = previous_outer_session_epoch;
    (void)wallpaper_io_rebind_worker_radio_stop(rebind_worker);
    return false;
}

static void wallpaper_io_rebind_publish_malformed(
    wallpaper_io_rebind_worker_t *worker,
    const wallpaper_io_rebind_event_t *event,
    wallpaper_rebind_error_t error)
{
    wallpaper_rebind_status_t status = {
        .state = WALLPAPER_REBIND_STATE_ERROR,
        .error = error,
    };
    memcpy(status.nonce, event->malformed_nonce, sizeof(status.nonce));
    uint8_t bytes[WALLPAPER_REBIND_STATUS_BYTES];
    if (wallpaper_rebind_encode_status(&status, bytes)) {
        (void)worker->ports.publish_rebind_status(
            worker->ports.ctx, &event->candidate, bytes);
    }
}

static void wallpaper_io_rebind_publish_busy(
    wallpaper_io_rebind_worker_t *worker,
    const wallpaper_io_rebind_event_t *event)
{
    wallpaper_rebind_status_t status = {
        .state = WALLPAPER_REBIND_STATE_BUSY,
        .error = WALLPAPER_REBIND_ERROR_BUSY,
    };
    memcpy(status.nonce, event->request.nonce, sizeof(status.nonce));
    uint8_t bytes[WALLPAPER_REBIND_STATUS_BYTES];
    if (wallpaper_rebind_encode_status(&status, bytes)) {
        (void)worker->ports.publish_rebind_status(
            worker->ports.ctx, &event->candidate, bytes);
    }
}

static void wallpaper_io_rebind_handle_frame(
    wallpaper_io_rebind_worker_t *worker,
    const wallpaper_io_rebind_event_t *event, uint64_t now_ms)
{
    if (event->frame_error != WALLPAPER_REBIND_ERROR_NONE) {
        wallpaper_io_rebind_publish_malformed(
            worker, event, event->frame_error);
        return;
    }
    if (event->request.opcode == WALLPAPER_REBIND_OPCODE_REQUEST &&
        event->admission_busy) {
        WALLPAPER_REBIND_DIAG("request rejected: transfer active");
        wallpaper_io_rebind_publish_busy(worker, event);
        return;
    }
    uint32_t passkey = 0U;
    if (wallpaper_io_request_needs_passkey(
            worker->service, &event->request)) {
        passkey = wallpaper_io_uniform_passkey(worker);
    } else if (worker->service->session.active) {
        passkey = worker->service->session.passkey;
    }
    WALLPAPER_REBIND_DIAG(
        "request opcode=%u frame_error=%u connected=%u owner=%u active=%u "
        "collision=%u pending=%u deferred=%u",
        (unsigned)event->request.opcode,
        (unsigned)event->frame_error,
        worker->connected ? 1U : 0U,
        worker->connected_owner ? 1U : 0U,
        worker->service->session.active ? 1U : 0U,
        worker->service->session.identity_collision_pending ? 1U : 0U,
        (unsigned)worker->service->pending_publication,
        worker->service->deferred_terminal ? 1U : 0U);
    const wallpaper_rebind_result_t result =
        wallpaper_rebind_service_request(
            worker->service, &event->candidate, &event->request,
            passkey, now_ms);
    if (result.status_ready && result.status_token != 0U &&
        result.status.state == WALLPAPER_REBIND_STATE_ARMED &&
        worker->service->same_identity &&
        worker->service->old_bond_deleted &&
        (!result.candidate_ready ||
         !worker->ports.mark_repeat_pairing_ready(
             worker->ports.ctx, &result.candidate))) {
        wallpaper_io_rebind_consume_result(
            worker, wallpaper_rebind_service_status_completed(
                        worker->service, result.status_token, false),
            false);
        return;
    }
    wallpaper_io_rebind_consume_result(worker, result, false);
}

static bool wallpaper_io_rebind_security_complete(
    wallpaper_owner_security_t security)
{
    return security.encrypted && security.authenticated &&
           security.bonded && security.secure_connections;
}

static void wallpaper_io_rebind_handle_busy(
    wallpaper_io_rebind_worker_t *worker)
{
    if (!worker->connected || worker->connected_owner) {
        return;
    }
    worker->ports.clear_candidate(worker->ports.ctx);
    worker->busy_terminal_marker.valid = true;
    worker->busy_terminal_marker.candidate =
        worker->connected_candidate;
    const wallpaper_rebind_status_t status = {
        .state = WALLPAPER_REBIND_STATE_ERROR,
        .error = WALLPAPER_REBIND_ERROR_INTERNAL,
    };
    uint8_t bytes[WALLPAPER_REBIND_STATUS_BYTES];
    if (wallpaper_rebind_encode_status(&status, bytes)) {
        (void)worker->ports.publish_rebind_status(
            worker->ports.ctx,
            &worker->busy_terminal_marker.candidate, bytes);
    }
    wallpaper_io_rebind_publish_ui(
        worker, &status, NULL,
        &worker->busy_terminal_marker.candidate, false);
    wallpaper_io_rebind_request_disconnect(
        worker, &worker->busy_terminal_marker.candidate);
}

static void wallpaper_io_rebind_finish_transport_stop(
    wallpaper_io_rebind_worker_t *worker)
{
    if (worker->teardown_requested && worker->transport_stop_quiescent &&
        !worker->recovery_blocked &&
        worker->transport_session_owned) {
        if (worker->ports.stop_advertising(worker->ports.ctx)) {
            worker->advertising_requested = false;
            worker->transport_session_owned = false;
            if (worker->failed_start_cleanup_pending) {
                /* The outer worker owns final epoch release.  Preserve the
                 * completed teardown marker so RADIO_STOP/shutdown can
                 * observe completion and keep polling any deferred terminal
                 * or staging cleanup before clearing the epoch. */
                worker->failed_start_cleanup_pending = false;
            }
        }
    }
}

static bool wallpaper_io_rebind_worker_radio_stop(
    wallpaper_io_rebind_worker_t *worker);

static void wallpaper_io_rebind_worker_handle_event(
    wallpaper_io_rebind_worker_t *worker,
    const wallpaper_io_rebind_event_t *event,
    bool event_is_current, uint64_t now_ms)
{
    if (worker == NULL || event == NULL || !event_is_current ||
        worker->active_session_epoch == 0U ||
        event->candidate.session_epoch != worker->active_session_epoch) {
        return;
    }
    if (event->type == WALLPAPER_IO_REBIND_EVENT_CONNECTED) {
        const bool exact_duplicate = worker->connected &&
            wallpaper_io_rebind_candidate_equal(
                &worker->connected_candidate, &event->candidate);
        worker->connected_candidate = event->candidate;
        worker->connected = true;
        if (worker->teardown_requested) {
            worker->connected_owner = false;
            if (!worker->disconnect_requested) {
                wallpaper_io_rebind_request_disconnect(
                    worker, &event->candidate);
            }
            return;
        }
        if (exact_duplicate) {
            return;
        }
        worker->connected_owner = wallpaper_owner_store_matches(
            worker->owners, event->candidate.peer);
        worker->ports.authorize_connection(
            worker->ports.ctx, &event->candidate,
            worker->connected_owner);
        if (worker->connected_owner &&
            !worker->ports.initiate_security(
                worker->ports.ctx, &event->candidate)) {
            worker->ports.authorize_connection(
                worker->ports.ctx, &event->candidate, false);
            worker->connected_owner = false;
            wallpaper_io_rebind_request_disconnect(
                worker, &event->candidate);
        }
        return;
    }
    if (event->type == WALLPAPER_IO_REBIND_EVENT_FRAME) {
        wallpaper_io_rebind_handle_frame(worker, event, now_ms);
        return;
    }
    if (event->type == WALLPAPER_IO_REBIND_EVENT_PASSKEY_DISPLAYED) {
        const wallpaper_rebind_result_t result =
            wallpaper_rebind_service_pairing(
                worker->service, &event->candidate, now_ms);
        const bool pairing_accepted =
            result.ui_ready && result.candidate_ready &&
            result.status.state == WALLPAPER_REBIND_STATE_ARMED &&
            wallpaper_io_rebind_candidate_equal(
                &result.candidate, &event->candidate);
        wallpaper_io_rebind_consume_result(
            worker, result, pairing_accepted);
        return;
    }
    if (event->type == WALLPAPER_IO_REBIND_EVENT_IDENTITY_RESOLVED) {
        const bool identity_was_resolved =
            worker->service->session.identity_resolved;
        const wallpaper_rebind_result_t result =
            wallpaper_rebind_service_identity_resolved(
                worker->service, &event->candidate, now_ms);
        const bool identity_accepted = !identity_was_resolved &&
            worker->service->session.active &&
            worker->service->session.identity_resolved &&
            !worker->service->session.identity_collision_pending &&
            wallpaper_io_rebind_candidate_equal(
                &worker->service->session.candidate,
                &event->candidate) &&
            wallpaper_io_rebind_candidate_equal(
                &worker->service->transaction_candidate,
                &event->candidate);
        const wallpaper_rebind_candidate_t connected_before =
            worker->connected_candidate;
        wallpaper_io_rebind_consume_result(worker, result, false);
        if (identity_accepted && worker->connected &&
            worker->connected_candidate.session_epoch ==
                event->candidate.session_epoch &&
            worker->connected_candidate.transport_generation ==
                event->candidate.transport_generation &&
            worker->connected_candidate.connection_incarnation ==
                event->candidate.connection_incarnation &&
            worker->connected_candidate.connection_handle ==
                event->candidate.connection_handle) {
            worker->connected_candidate = event->candidate;
            if (wallpaper_io_rebind_marker_matches(
                    &worker->pairing_marker, &connected_before)) {
                worker->pairing_marker.candidate = event->candidate;
            }
        }
        return;
    }
    if (event->type == WALLPAPER_IO_REBIND_EVENT_SECURED) {
        if (worker->service->session.active) {
            wallpaper_io_rebind_consume_result(
                worker, wallpaper_rebind_service_secured(
                            worker->service, &event->candidate,
                            event->security, now_ms),
                false);
        } else if (wallpaper_owner_store_matches(
                       worker->owners, event->candidate.peer)) {
            if (wallpaper_io_rebind_security_complete(event->security)) {
                worker->ports.authorize_connection(
                    worker->ports.ctx, &event->candidate, true);
                const wallpaper_rebind_status_t ready = {
                    .state = WALLPAPER_REBIND_STATE_IDLE,
                    .error = WALLPAPER_REBIND_ERROR_NONE,
                };
                wallpaper_io_rebind_publish_ui(
                    worker, &ready, NULL, &event->candidate, false);
            } else {
                worker->ports.authorize_connection(
                    worker->ports.ctx, &event->candidate, false);
                worker->connected_owner = false;
                if (worker->ports.rebind_request_pending(
                        worker->ports.ctx, &event->candidate)) {
                    /*
                     * An exact suffix-07 request is already queued behind
                     * terminal-first authentication failure.  Keep the
                     * connection unauthorized so every other GATT remains
                     * gated, but let that request establish the verified
                     * same-identity repeat-pairing transaction.
                     */
                    return;
                }
                const wallpaper_rebind_status_t failure = {
                    .state = WALLPAPER_REBIND_STATE_ERROR,
                    .error = WALLPAPER_REBIND_ERROR_SECURITY_FAILED,
                };
                wallpaper_io_rebind_publish_ui(
                    worker, &failure, NULL, &event->candidate, false);
                wallpaper_io_rebind_request_disconnect(
                    worker, &event->candidate);
            }
        }
        return;
    }
    if (event->type == WALLPAPER_IO_REBIND_EVENT_DISCONNECTED) {
        if (wallpaper_io_rebind_marker_matches(
                &worker->disconnect_retry_marker,
                &event->candidate)) {
            wallpaper_io_rebind_clear_marker(
                &worker->disconnect_retry_marker);
        }
        const bool restore_busy_terminal =
            wallpaper_io_rebind_marker_matches(
                &worker->busy_terminal_marker, &event->candidate);
        const wallpaper_rebind_result_t result =
            wallpaper_rebind_service_disconnect(
                worker->service, &event->candidate,
                event->occurred_at_valid
                    ? event->occurred_at_ms
                    : now_ms);
        if (!result.disconnect_recovery_ready) {
            worker->recovery_blocked = true;
            worker->recovery_fault_latched = true;
            worker->fault_recovery_candidate = event->candidate;
            worker->fault_recovery_candidate_valid = true;
        }
        wallpaper_io_rebind_consume_result(worker, result, false);
        if (!result.disconnect_recovery_ready &&
            worker->teardown_requested) {
            (void)wallpaper_io_rebind_acknowledge_fault_recovery_for_stop(
                worker);
        }
        if (worker->connected && wallpaper_io_rebind_candidate_equal(
                                     &worker->connected_candidate,
                                     &event->candidate)) {
            worker->connected = false;
            worker->connected_owner = false;
            memset(&worker->connected_candidate, 0,
                   sizeof(worker->connected_candidate));
        }
        worker->disconnect_requested = false;
        wallpaper_io_rebind_finish_transport_stop(worker);
        if (restore_busy_terminal) {
            const wallpaper_rebind_status_t busy_failure = {
                .state = WALLPAPER_REBIND_STATE_ERROR,
                .error = WALLPAPER_REBIND_ERROR_INTERNAL,
            };
            wallpaper_io_rebind_publish_ui(
                worker, &busy_failure, NULL,
                &worker->busy_terminal_marker.candidate, false);
            wallpaper_io_rebind_clear_marker(
                &worker->busy_terminal_marker);
        }
        return;
    }
    if (event->type == WALLPAPER_IO_REBIND_EVENT_BUSY) {
        wallpaper_io_rebind_handle_busy(worker);
    }
}

static void wallpaper_io_rebind_worker_cancel_active(
    wallpaper_io_rebind_worker_t *worker)
{
    if (worker == NULL || worker->service == NULL ||
        worker->teardown_requested) {
        return;
    }
    WALLPAPER_REBIND_DIAG("local cancel requested");
    wallpaper_io_rebind_consume_result(
        worker, wallpaper_rebind_service_close(worker->service), false);
}

static void wallpaper_io_rebind_worker_poll(
    wallpaper_io_rebind_worker_t *worker, uint64_t now_ms)
{
    if (worker == NULL || worker->active_session_epoch == 0U) {
        return;
    }
    if (worker->teardown_requested && !worker->stop_begin_succeeded) {
        worker->stop_begin_succeeded = worker->ports.begin_stop(
            worker->ports.ctx, worker->active_session_epoch);
        if (!worker->stop_begin_succeeded) {
            return;
        }
    }
    if (worker->disconnect_retry_marker.valid &&
        !worker->disconnect_requested) {
        if (worker->connected &&
            wallpaper_io_rebind_candidate_equal(
                &worker->connected_candidate,
                &worker->disconnect_retry_marker.candidate)) {
            wallpaper_io_rebind_request_disconnect(
                worker, &worker->disconnect_retry_marker.candidate);
        } else {
            wallpaper_io_rebind_clear_marker(
                &worker->disconnect_retry_marker);
        }
    }
    if (worker->recovery_blocked) {
        if (!worker->acknowledged_recovery_pending) {
            /*
             * A persistence fault deliberately withholds the normal
             * disconnect acknowledgement.  Stop is the sole exception: it
             * may release the exact volatile recovery hold while leaving the
             * durable journal and fault latch untouched.  Retry this exact
             * acknowledgement on every poll because transport stop intent
             * may not yet have reached the quiescence barrier.
             */
            if (!wallpaper_io_rebind_acknowledge_fault_recovery_for_stop(
                    worker)) {
                return;
            }
        }
        if (worker->acknowledged_recovery_for_stop) {
            wallpaper_rebind_candidate_t replacement = {0};
            const wallpaper_io_rebind_stop_status_t status =
                worker->ports.disconnect_stop_status(
                    worker->ports.ctx,
                    &worker->acknowledged_recovery_candidate,
                    &replacement);
            if (status == WALLPAPER_IO_REBIND_STOP_RECONNECT) {
                if (replacement.session_epoch !=
                        worker->active_session_epoch ||
                    replacement.transport_generation !=
                        worker->acknowledged_recovery_candidate
                            .transport_generation ||
                    replacement.connection_incarnation == 0U ||
                    replacement.peer.length == 0U ||
                    wallpaper_io_rebind_candidate_equal(
                        &replacement,
                        &worker->acknowledged_recovery_candidate)) {
                    return;
                }
                /*
                 * The exact stop acknowledgement for the old connection is
                 * complete once the transport exposes a replacement.  Retire
                 * it before requesting B's disconnect so a faulted B can
                 * install and acknowledge its own exact recovery candidate.
                 */
                const wallpaper_rebind_candidate_t completed_candidate =
                    worker->acknowledged_recovery_candidate;
                worker->acknowledged_recovery_pending = false;
                worker->acknowledged_recovery_for_stop = false;
                memset(&worker->acknowledged_recovery_candidate, 0,
                       sizeof(worker->acknowledged_recovery_candidate));
                if (worker->fault_recovery_candidate_valid &&
                    wallpaper_io_rebind_candidate_equal(
                        &worker->fault_recovery_candidate,
                        &completed_candidate)) {
                    worker->fault_recovery_candidate_valid = false;
                    memset(&worker->fault_recovery_candidate, 0,
                           sizeof(worker->fault_recovery_candidate));
                }
                worker->recovery_blocked = false;
                worker->connected_candidate = replacement;
                worker->connected = true;
                worker->connected_owner = false;
                if (!worker->disconnect_requested) {
                    wallpaper_io_rebind_request_disconnect(
                        worker, &replacement);
                }
                return;
            }
            if (status != WALLPAPER_IO_REBIND_STOP_QUIESCENT) {
                return;
            }
        } else if (!worker->ports.disconnect_recovery_released(
                       worker->ports.ctx,
                       &worker->acknowledged_recovery_candidate)) {
            return;
        }
        const bool stop_recovery =
            worker->acknowledged_recovery_for_stop;
        worker->acknowledged_recovery_pending = false;
        worker->acknowledged_recovery_for_stop = false;
        memset(&worker->acknowledged_recovery_candidate, 0,
               sizeof(worker->acknowledged_recovery_candidate));
        if (stop_recovery && worker->recovery_fault_latched) {
            worker->fault_recovery_candidate_valid = false;
            memset(&worker->fault_recovery_candidate, 0,
                   sizeof(worker->fault_recovery_candidate));
        }
        worker->recovery_blocked = false;
        worker->transport_stop_quiescent =
            stop_recovery;
    }
    if (worker->teardown_requested &&
        !worker->transport_stop_quiescent) {
        wallpaper_rebind_candidate_t replacement = {0};
        const wallpaper_io_rebind_stop_status_t status =
            worker->ports.disconnect_stop_status(
                worker->ports.ctx, NULL, &replacement);
        if (status == WALLPAPER_IO_REBIND_STOP_RECONNECT) {
            if (replacement.session_epoch !=
                    worker->active_session_epoch ||
                replacement.transport_generation == 0U ||
                replacement.connection_incarnation == 0U ||
                replacement.peer.length == 0U) {
                return;
            }
            worker->connected_candidate = replacement;
            worker->connected = true;
            worker->connected_owner = false;
            if (!worker->disconnect_requested) {
                wallpaper_io_rebind_request_disconnect(
                    worker, &replacement);
            }
            return;
        }
        if (status != WALLPAPER_IO_REBIND_STOP_QUIESCENT) {
            return;
        }
        worker->connected = false;
        worker->connected_owner = false;
        worker->disconnect_requested = false;
        memset(&worker->connected_candidate, 0,
               sizeof(worker->connected_candidate));
        worker->transport_stop_quiescent = true;
    }
    wallpaper_io_rebind_finish_transport_stop(worker);
    if (!worker->teardown_requested && worker->advertising_requested &&
        worker->ports.advertising_status(worker->ports.ctx) ==
            WALLPAPER_BLE_ADVERTISING_FAILED) {
        (void)wallpaper_io_rebind_worker_radio_stop(worker);
        const wallpaper_rebind_status_t failure = {
            .state = WALLPAPER_REBIND_STATE_ERROR,
            .error = WALLPAPER_REBIND_ERROR_INTERNAL,
        };
        wallpaper_io_rebind_publish_ui(
            worker, &failure, NULL, NULL, false);
    }
    if (worker->busy_terminal_marker.valid ||
        !worker->service->session.active) {
        return;
    }
    const wallpaper_rebind_candidate_t *candidate =
        worker->service->session.identity_collision_pending
            ? &worker->service->session.identity_collision_candidate
            : &worker->service->session.candidate;
    if (!worker->ports.candidate_is_current(
            worker->ports.ctx, candidate)) {
        return;
    }
    wallpaper_io_rebind_consume_result(
        worker, wallpaper_rebind_service_poll(
                    worker->service, now_ms),
        false);
}

static bool wallpaper_io_rebind_worker_teardown_complete(
    const wallpaper_io_rebind_worker_t *worker)
{
    return worker != NULL && worker->teardown_requested &&
           !worker->connected && !worker->disconnect_requested &&
           !worker->recovery_blocked && !worker->advertising_requested &&
           !worker->transport_session_owned &&
           !worker->service->session.active &&
           worker->service->pending_status_token == 0U &&
           !worker->service->deferred_terminal;
}

static bool wallpaper_io_rebind_worker_radio_stop(
    wallpaper_io_rebind_worker_t *worker)
{
    if (worker == NULL) {
        return false;
    }
    WALLPAPER_REBIND_DIAG(
        "radio_stop active=%u collision=%u pending=%u deferred=%u connected=%u",
        worker->service->session.active ? 1U : 0U,
        worker->service->session.identity_collision_pending ? 1U : 0U,
        (unsigned)worker->service->pending_publication,
        worker->service->deferred_terminal ? 1U : 0U,
        worker->connected ? 1U : 0U);
    worker->teardown_requested = true;
    worker->stop_begin_succeeded = worker->ports.begin_stop(
        worker->ports.ctx, worker->active_session_epoch);
    worker->transport_stop_quiescent = false;
    wallpaper_io_rebind_consume_result(
        worker, wallpaper_rebind_service_close(worker->service), false);
    wallpaper_io_rebind_clear_session_markers(worker);
    (void)wallpaper_io_rebind_acknowledge_fault_recovery_for_stop(worker);
    if (worker->connected && !worker->disconnect_requested) {
        wallpaper_io_rebind_request_disconnect(
            worker, &worker->connected_candidate);
    }
    wallpaper_io_rebind_finish_transport_stop(worker);
    return wallpaper_io_rebind_worker_teardown_complete(worker);
}

static bool wallpaper_io_rebind_worker_factory_reset(
    wallpaper_io_rebind_worker_t *worker)
{
    if (worker == NULL ||
        !wallpaper_rebind_service_factory_reset(worker->service)) {
        return false;
    }
    memset(&worker->connected_candidate, 0,
           sizeof(worker->connected_candidate));
    worker->active_session_epoch = 0U;
    worker->connected = false;
    worker->connected_owner = false;
    worker->boot_reconciled = false;
    worker->boot_ready = false;
    worker->advertising_requested = false;
    worker->transport_session_owned = false;
    worker->teardown_requested = false;
    worker->disconnect_requested = false;
    worker->recovery_blocked = false;
    worker->fault_recovery_candidate_valid = false;
    worker->recovery_fault_latched = false;
    worker->acknowledged_recovery_pending = false;
    worker->acknowledged_recovery_for_stop = false;
    worker->stop_begin_succeeded = false;
    worker->transport_stop_quiescent = false;
    worker->radio_start_failure_pending = false;
    worker->failed_start_cleanup_pending = false;
    memset(&worker->acknowledged_recovery_candidate, 0,
           sizeof(worker->acknowledged_recovery_candidate));
    memset(&worker->fault_recovery_candidate, 0,
           sizeof(worker->fault_recovery_candidate));
    wallpaper_io_rebind_clear_session_markers(worker);
    return true;
}

static bool wallpaper_io_worker_shutdown_can_exit(
    bool rebind_teardown_complete, bool staging_live,
    bool transport_idle)
{
    return rebind_teardown_complete && !staging_live &&
           transport_idle;
}

#endif

#ifndef WALLPAPER_IO_REBIND_WORKER_HOST_TEST
typedef enum {
    WALLPAPER_IO_CATALOG_INVALIDATION_NONE = 0,
    WALLPAPER_IO_CATALOG_INVALIDATED_RESERVE_EVICTION,
    WALLPAPER_IO_CATALOG_INVALIDATED_COMMIT,
    WALLPAPER_IO_CATALOG_INVALIDATED_FACTORY_RESET,
} wallpaper_io_catalog_invalidation_reason_t;

typedef struct {
    wallpaper_io_catalog_invalidation_reason_t reason;
    uint32_t catalog_revision;
} wallpaper_io_catalog_invalidation_t;

static bool wallpaper_io_catalog_invalidation_pending(
    const wallpaper_io_catalog_invalidation_t *invalidation)
{
    return invalidation != NULL &&
           invalidation->reason !=
               WALLPAPER_IO_CATALOG_INVALIDATION_NONE;
}

static void wallpaper_io_catalog_invalidation_latch(
    wallpaper_io_catalog_invalidation_t *invalidation,
    wallpaper_io_catalog_invalidation_reason_t reason,
    uint32_t catalog_revision)
{
    if (invalidation == NULL ||
        reason == WALLPAPER_IO_CATALOG_INVALIDATION_NONE ||
        catalog_revision == 0U) {
        return;
    }
    if (invalidation->reason ==
            WALLPAPER_IO_CATALOG_INVALIDATED_FACTORY_RESET &&
        reason != WALLPAPER_IO_CATALOG_INVALIDATED_FACTORY_RESET) {
        return;
    }
    invalidation->reason = reason;
    invalidation->catalog_revision = catalog_revision;
}

static void wallpaper_io_catalog_invalidation_delivered(
    wallpaper_io_catalog_invalidation_t *invalidation)
{
    if (invalidation == NULL) {
        return;
    }
    invalidation->reason = WALLPAPER_IO_CATALOG_INVALIDATION_NONE;
    invalidation->catalog_revision = 0U;
}

static void wallpaper_io_catalog_commit_delivery_complete(
    wallpaper_io_catalog_invalidation_t *invalidation,
    uint32_t catalog_revision, bool delivered)
{
    if (delivered && invalidation != NULL &&
        invalidation->reason !=
            WALLPAPER_IO_CATALOG_INVALIDATED_FACTORY_RESET &&
        invalidation->catalog_revision <= catalog_revision) {
        wallpaper_io_catalog_invalidation_delivered(invalidation);
    } else if (!delivered && invalidation != NULL &&
               invalidation->reason !=
                   WALLPAPER_IO_CATALOG_INVALIDATED_FACTORY_RESET &&
               (!wallpaper_io_catalog_invalidation_pending(invalidation) ||
                invalidation->catalog_revision <= catalog_revision)) {
        wallpaper_io_catalog_invalidation_latch(
            invalidation, WALLPAPER_IO_CATALOG_INVALIDATED_COMMIT,
            catalog_revision);
    }
}

typedef uint32_t (*wallpaper_io_catalog_revision_fn)(void *ctx);
typedef bool (*wallpaper_io_catalog_invalidation_emit_fn)(
    void *ctx, wallpaper_io_catalog_invalidation_reason_t reason,
    uint32_t catalog_revision);

static void wallpaper_io_catalog_committed_status_complete(
    const wallpaper_status_frame_t *status, uint32_t catalog_revision,
    wallpaper_io_catalog_invalidation_t *invalidation,
    wallpaper_io_catalog_invalidation_emit_fn emit, void *ctx)
{
    if (status == NULL || status->state != WALLPAPER_STATE_COMMITTED ||
        status->item_id == 0U || emit == NULL) {
        return;
    }
    const bool delivered = emit(
        ctx, WALLPAPER_IO_CATALOG_INVALIDATED_COMMIT,
        catalog_revision);
    wallpaper_io_catalog_commit_delivery_complete(
        invalidation, catalog_revision, delivered);
}

static bool wallpaper_io_commit_verified_media_observing_revision(
    const wallpaper_commit_metadata_t *metadata, void *ctx,
    wallpaper_io_commit_static_fn commit_static,
    wallpaper_io_commit_media_fn commit_media,
    wallpaper_io_catalog_revision_fn catalog_revision,
    wallpaper_io_catalog_invalidation_t *invalidation,
    uint32_t *item_id)
{
    if (catalog_revision == NULL || invalidation == NULL) {
        return false;
    }
    const uint32_t revision_before = catalog_revision(ctx);
    const bool committed = wallpaper_io_commit_verified_media(
        metadata, ctx, commit_static, commit_media, item_id);
    const uint32_t revision_after = catalog_revision(ctx);
    if (revision_after != revision_before) {
        wallpaper_io_catalog_invalidation_latch(
            invalidation, WALLPAPER_IO_CATALOG_INVALIDATED_COMMIT,
            revision_after);
    }
    return committed;
}

static bool wallpaper_io_catalog_invalidation_publish(
    wallpaper_io_catalog_invalidation_t *invalidation,
    wallpaper_io_catalog_invalidation_emit_fn emit, void *ctx)
{
    if (!wallpaper_io_catalog_invalidation_pending(invalidation)) {
        return true;
    }
    if (emit == NULL ||
        !emit(
            ctx, invalidation->reason,
            invalidation->catalog_revision)) {
        return false;
    }
    wallpaper_io_catalog_invalidation_delivered(invalidation);
    return true;
}

static bool wallpaper_io_catalog_commit_response_complete(
    const wallpaper_status_frame_t *status,
    wallpaper_io_catalog_invalidation_t *invalidation,
    wallpaper_io_catalog_invalidation_emit_fn emit, void *ctx)
{
    if (status == NULL) {
        return false;
    }
    if (status->state == WALLPAPER_STATE_COMMITTED) {
        return true;
    }
    return wallpaper_io_catalog_invalidation_publish(
        invalidation, emit, ctx);
}

typedef bool (*wallpaper_io_commit_wire_emit_fn)(
    void *ctx, const wallpaper_status_frame_t *status);
typedef void (*wallpaper_io_commit_transfer_emit_fn)(
    void *ctx, const wallpaper_status_frame_t *status);
typedef void (*wallpaper_io_commit_finalize_fn)(void *ctx);
typedef bool (*wallpaper_io_commit_refresh_fn)(void *ctx);

static wallpaper_status_frame_t wallpaper_io_handle_commit_event(
    wallpaper_transfer_service_t *transfer,
    wallpaper_transfer_peer_t peer, uint32_t transfer_id,
    uint8_t request_version, uint64_t now_seconds_value,
    wallpaper_io_catalog_invalidation_t *invalidation,
    wallpaper_io_commit_wire_emit_fn emit_wire,
    wallpaper_io_commit_transfer_emit_fn emit_transfer,
    wallpaper_io_catalog_invalidation_emit_fn emit_invalidation,
    wallpaper_io_commit_finalize_fn finalize,
    wallpaper_io_commit_refresh_fn refresh, void *ctx)
{
    const wallpaper_status_frame_t status =
        wallpaper_transfer_service_commit(
            transfer, peer, transfer_id, request_version,
            now_seconds_value);
    if (emit_wire != NULL) {
        (void)emit_wire(ctx, &status);
    }
    if (emit_transfer != NULL) {
        emit_transfer(ctx, &status);
    }
    (void)wallpaper_io_catalog_commit_response_complete(
        &status, invalidation, emit_invalidation, ctx);
    if (finalize != NULL) {
        finalize(ctx);
    }
    if (refresh != NULL) {
        (void)refresh(ctx);
    }
    return status;
}

typedef bool (*wallpaper_io_staging_close_fn)(void *ctx);
typedef bool (*wallpaper_io_staging_open_fn)(
    void *ctx, const char *key, uint32_t total_length);
typedef bool (*wallpaper_io_staging_append_fn)(
    void *ctx, uint32_t offset, const uint8_t *bytes, uint16_t length);
typedef bool (*wallpaper_io_staging_sync_fn)(void *ctx);
typedef bool (*wallpaper_io_staging_read_fn)(
    void *ctx, uint32_t offset, uint8_t *bytes, size_t length);

typedef struct {
    wallpaper_repository_t *repository;
    eebadge_blob_store_t *blobs;
    wallpaper_io_catalog_invalidation_t *catalog_invalidation;
    wallpaper_transfer_storage_error_t *last_error;
    const char *staging_key;
    wallpaper_io_staging_close_fn close;
    wallpaper_io_staging_open_fn open;
    wallpaper_io_staging_append_fn append;
    wallpaper_io_staging_sync_fn sync;
    wallpaper_io_staging_read_fn read;
    void *stream_ctx;
} wallpaper_io_storage_adapter_t;

#ifdef WALLPAPER_IO_WORKER_HOST_TEST
#define WALLPAPER_IO_BEGIN_NOW_US() INT64_C(0)
#define WALLPAPER_IO_BEGIN_DIAG(stage, started_us, succeeded) \
    do { \
        (void)(stage); \
        (void)(started_us); \
        (void)(succeeded); \
    } while (0)
#else
#define WALLPAPER_IO_BEGIN_NOW_US() esp_timer_get_time()
#define WALLPAPER_IO_BEGIN_DIAG(stage, started_us, succeeded) \
    ESP_LOGI( \
        "wallpaper_io", \
        "EEBADGE_BLE_BEGIN_STAGE stage=%s succeeded=%u elapsed_us=%" PRId64, \
        (stage), (succeeded) ? 1U : 0U, \
        esp_timer_get_time() - (started_us))
#endif

static bool wallpaper_io_storage_adapter_is_valid(
    const wallpaper_io_storage_adapter_t *adapter)
{
    return adapter != NULL && adapter->repository != NULL &&
           adapter->blobs != NULL &&
           adapter->catalog_invalidation != NULL &&
           adapter->last_error != NULL && adapter->staging_key != NULL &&
           adapter->close != NULL && adapter->open != NULL &&
           adapter->append != NULL && adapter->sync != NULL &&
           adapter->read != NULL;
}

static wallpaper_transfer_storage_error_t
wallpaper_io_storage_blob_error(
    const wallpaper_io_storage_adapter_t *adapter)
{
    return eebadge_blob_last_error(adapter->blobs) ==
                   EEBADGE_STORAGE_ERROR_FULL
               ? WALLPAPER_TRANSFER_STORAGE_FULL
               : WALLPAPER_TRANSFER_STORAGE_IO;
}

static bool wallpaper_io_storage_begin_adapter(
    wallpaper_io_storage_adapter_t *adapter, uint32_t total_length,
    const uint8_t sha256[WALLPAPER_SHA256_BYTES],
    uint32_t selected_item_id)
{
    if (!wallpaper_io_storage_adapter_is_valid(adapter) ||
        sha256 == NULL) {
        return false;
    }
    int64_t stage_started_us = WALLPAPER_IO_BEGIN_NOW_US();
    const bool closed = adapter->close(adapter->stream_ctx);
    WALLPAPER_IO_BEGIN_DIAG("close", stage_started_us, closed);
    if (!closed) {
        *adapter->last_error = wallpaper_io_storage_blob_error(adapter);
        return false;
    }
    stage_started_us = WALLPAPER_IO_BEGIN_NOW_US();
    const bool stale_removed =
        eebadge_blob_remove(adapter->blobs, adapter->staging_key);
    WALLPAPER_IO_BEGIN_DIAG("remove_stale", stage_started_us, stale_removed);
    if (!stale_removed) {
        *adapter->last_error = wallpaper_io_storage_blob_error(adapter);
        return false;
    }
    stage_started_us = WALLPAPER_IO_BEGIN_NOW_US();
    const uint32_t revision_before =
        wallpaper_repository_catalog_revision(adapter->repository);
    const wallpaper_repository_reserve_result_t reserved =
        wallpaper_repository_reserve(
            adapter->repository, total_length, sha256,
            selected_item_id);
    WALLPAPER_IO_BEGIN_DIAG(
        "reserve", stage_started_us,
        reserved == WALLPAPER_REPOSITORY_RESERVE_OK);
    const uint32_t revision_after =
        wallpaper_repository_catalog_revision(adapter->repository);
    if (revision_after != revision_before) {
        wallpaper_io_catalog_invalidation_latch(
            adapter->catalog_invalidation,
            WALLPAPER_IO_CATALOG_INVALIDATED_RESERVE_EVICTION,
            revision_after);
    }
    if (reserved != WALLPAPER_REPOSITORY_RESERVE_OK) {
        *adapter->last_error =
            reserved == WALLPAPER_REPOSITORY_RESERVE_FULL
                ? WALLPAPER_TRANSFER_STORAGE_FULL
                : WALLPAPER_TRANSFER_STORAGE_IO;
        return false;
    }
    stage_started_us = WALLPAPER_IO_BEGIN_NOW_US();
    const bool opened = adapter->open(
        adapter->stream_ctx, adapter->staging_key, total_length);
    WALLPAPER_IO_BEGIN_DIAG("open", stage_started_us, opened);
    if (!opened) {
        *adapter->last_error = wallpaper_io_storage_blob_error(adapter);
        (void)wallpaper_repository_release_reservation(
            adapter->repository);
        return false;
    }
    return true;
}

static bool wallpaper_io_storage_append_adapter(
    wallpaper_io_storage_adapter_t *adapter, uint32_t offset,
    const uint8_t *bytes, uint16_t length)
{
    if (!wallpaper_io_storage_adapter_is_valid(adapter) ||
        !adapter->append(
            adapter->stream_ctx, offset, bytes, length)) {
        if (adapter != NULL && adapter->last_error != NULL &&
            adapter->blobs != NULL) {
            *adapter->last_error =
                wallpaper_io_storage_blob_error(adapter);
        }
        return false;
    }
    return true;
}

static bool wallpaper_io_storage_sync_adapter(
    wallpaper_io_storage_adapter_t *adapter)
{
    if (!wallpaper_io_storage_adapter_is_valid(adapter) ||
        !adapter->sync(adapter->stream_ctx)) {
        if (adapter != NULL && adapter->last_error != NULL &&
            adapter->blobs != NULL) {
            *adapter->last_error =
                wallpaper_io_storage_blob_error(adapter);
        }
        return false;
    }
    return true;
}

static size_t wallpaper_io_storage_read_adapter(
    wallpaper_io_storage_adapter_t *adapter, uint32_t offset,
    uint8_t *bytes, size_t length)
{
    if (!wallpaper_io_storage_adapter_is_valid(adapter) ||
        !adapter->read(
            adapter->stream_ctx, offset, bytes, length)) {
        if (adapter != NULL && adapter->last_error != NULL &&
            adapter->blobs != NULL) {
            *adapter->last_error =
                wallpaper_io_storage_blob_error(adapter);
        }
        return 0U;
    }
    return length;
}

static wallpaper_repository_commit_result_t
wallpaper_io_storage_commit_repository_observing_revision(
    wallpaper_io_storage_adapter_t *adapter,
    const wallpaper_commit_metadata_t *metadata, uint32_t *item_id)
{
    char title[WALLPAPER_NAME_MAX_BYTES + 1U] = {0};
    memcpy(title, metadata->name, metadata->name_length);
    const uint32_t revision_before =
        wallpaper_repository_catalog_revision(adapter->repository);
    wallpaper_repository_commit_result_t result;
    if (metadata->media_kind == WALLPAPER_PROTOCOL_MEDIA_ANIMATION) {
        const wallpaper_repository_media_t media = {
            .kind = WALLPAPER_MEDIA_ANIMATION,
            .package_version = metadata->package_version,
            .frame_count = metadata->frame_count,
            .duration_ticks = metadata->total_duration_ticks,
        };
        result =
            wallpaper_repository_commit_verified_media_staging_result(
                adapter->repository, adapter->staging_key, title,
                metadata->total_length, metadata->sha256,
                &media, item_id);
    } else {
        result = wallpaper_repository_commit_verified_staging_result(
            adapter->repository, adapter->staging_key, title,
            metadata->total_length, metadata->sha256, item_id);
    }
    const uint32_t revision_after =
        wallpaper_repository_catalog_revision(adapter->repository);
    if (revision_after != revision_before) {
        wallpaper_io_catalog_invalidation_latch(
            adapter->catalog_invalidation,
            WALLPAPER_IO_CATALOG_INVALIDATED_COMMIT,
            revision_after);
    }
    return result;
}

static wallpaper_transfer_storage_commit_result_t
wallpaper_io_storage_commit_adapter(
    wallpaper_io_storage_adapter_t *adapter,
    const wallpaper_commit_metadata_t *metadata, uint32_t *item_id)
{
    if (item_id != NULL) {
        *item_id = 0U;
    }
    if (!wallpaper_io_storage_adapter_is_valid(adapter) ||
        metadata == NULL || item_id == NULL ||
        (metadata->media_kind == WALLPAPER_PROTOCOL_MEDIA_STATIC &&
         metadata->total_length != WALLPAPER_CANONICAL_TOTAL_LENGTH) ||
        metadata->name_length > WALLPAPER_NAME_MAX_BYTES) {
        if (adapter != NULL && adapter->last_error != NULL) {
            *adapter->last_error = WALLPAPER_TRANSFER_STORAGE_IO;
        }
        if (adapter != NULL && adapter->repository != NULL) {
            (void)wallpaper_repository_release_reservation(
                adapter->repository);
        }
        return WALLPAPER_TRANSFER_STORAGE_COMMIT_FAILED_PRESERVE_STAGING;
    }
    if (!adapter->close(adapter->stream_ctx)) {
        const wallpaper_transfer_storage_error_t error =
            wallpaper_io_storage_blob_error(adapter);
        (void)wallpaper_repository_release_reservation(
            adapter->repository);
        *adapter->last_error = error;
        return WALLPAPER_TRANSFER_STORAGE_COMMIT_FAILED_PRESERVE_STAGING;
    }
    const wallpaper_repository_commit_result_t commit_result =
        wallpaper_io_storage_commit_repository_observing_revision(
            adapter, metadata, item_id);
    if (commit_result != WALLPAPER_REPOSITORY_COMMIT_SUCCEEDED) {
        const wallpaper_transfer_storage_error_t error =
            wallpaper_io_storage_blob_error(adapter);
        *item_id = 0U;
        (void)wallpaper_repository_release_reservation(
            adapter->repository);
        *adapter->last_error = error;
        return commit_result ==
                       WALLPAPER_REPOSITORY_COMMIT_FAILED_STAGING_PRESERVED
                   ? WALLPAPER_TRANSFER_STORAGE_COMMIT_FAILED_PRESERVE_STAGING
                   : WALLPAPER_TRANSFER_STORAGE_COMMIT_FAILED_STAGING_UNCONFIRMED;
    }
    return WALLPAPER_TRANSFER_STORAGE_COMMIT_SUCCEEDED;
}

static bool wallpaper_io_storage_abort_adapter(
    wallpaper_io_storage_adapter_t *adapter)
{
    if (!wallpaper_io_storage_adapter_is_valid(adapter)) {
        return false;
    }
    const bool closed = adapter->close(adapter->stream_ctx);
    const bool removed = eebadge_blob_remove(
        adapter->blobs, adapter->staging_key);
    const bool reservation_was_active =
        adapter->repository->reservation_active;
    const bool reservation_release_result =
        wallpaper_repository_release_reservation(adapter->repository);
    const bool reservation_released =
        !reservation_was_active || reservation_release_result;
    if (!closed || !removed || !reservation_released) {
        *adapter->last_error = wallpaper_io_storage_blob_error(adapter);
        return false;
    }
    return true;
}
#endif

#define WALLPAPER_IO_UPLOAD_KEY "wp_upload.tmp"

#ifndef WALLPAPER_IO_WORKER_HOST_TEST

#define WALLPAPER_IO_LEGACY_NVS_NAMESPACE "wallpaper"
#define WALLPAPER_IO_REPOSITORY_NVS_NAMESPACE "wp_repo"
#define WALLPAPER_IO_AUTH_NVS_NAMESPACE "wp_auth"
#define WALLPAPER_IO_BLOB_PATH "/wallpapers"
#define WALLPAPER_IO_BLOB_PARTITION "storage"
#define WALLPAPER_IO_LOGICAL_WINDOW 4U
/*
 * The 3,103,990-byte acceptance asset occupies 6,123 data pages and 25 index
 * pages at the configured 512-byte SPIFFS page size: 6,148 * 507 bytes.
 * Preserve another 64 KiB so COMMIT metadata publication cannot consume the
 * filesystem's emergency margin.
 */
#define WALLPAPER_IO_REQUIRED_WRITABLE_BYTES 3182572U
#define WALLPAPER_IO_RESET_QUEUE_DEPTH 1U
#define WALLPAPER_IO_RESET_TIMEOUT_MS 5000U
#define WALLPAPER_IO_STOP_TIMEOUT_MS 5000U

_Static_assert(WALLPAPER_ANIMATION_FRAME_BYTES == 434312U,
               "Animated wallpaper validation frame budget changed");
_Static_assert(WALLPAPER_ANIMATION_TILE_SCRATCH_BYTES == 768U,
               "Animated wallpaper scratch budget changed");
_Static_assert(
    WALLPAPER_REPOSITORY_RESERVE_BYTES ==
        WALLPAPER_STORAGE_INFO_RESERVE_BYTES,
    "Storage Info reserve must match repository admission control");
_Static_assert(
    WALLPAPER_MANIFEST_MAX_ITEMS ==
        WALLPAPER_STORAGE_INFO_CUSTOM_LIMIT,
    "Storage Info limit must match durable manifest capacity");

typedef struct {
    task_wallpaper_t *business;
    wallpaper_ble_transport_t transport;
    wallpaper_owner_store_t owner_store;
    wallpaper_repository_t repository;
    wallpaper_transfer_service_t transfer;
    wallpaper_rebind_service_t rebind;
    wallpaper_io_rebind_worker_t rebind_worker;
    wallpaper_repository_config_t repository_config;
    eebadge_spiffs_context_t spiffs;
    eebadge_nvs_context_t legacy_nvs;
    eebadge_nvs_context_t repository_nvs;
    eebadge_nvs_context_t auth_nvs;
    eebadge_blob_store_t blobs;
    eebadge_directory_blob_stream_t upload_stream;
    eebadge_kv_store_t repository_kv;
    eebadge_kv_store_t auth_kv;
    wallpaper_io_storage_adapter_t storage_adapter;
    uint8_t legacy_migration_value[WALLPAPER_MANIFEST_SERIALIZED_BYTES];
    uint8_t legacy_migration_readback[WALLPAPER_MANIFEST_SERIALIZED_BYTES];
    wallpaper_transfer_storage_error_t last_storage_error;
    TaskHandle_t task_handle;
    QueueHandle_t reset_queue;
    SemaphoreHandle_t reset_lock;
    SemaphoreHandle_t reset_done;
    SemaphoreHandle_t initialization_done;
    SemaphoreHandle_t worker_exited;
    esp_err_t initialization_error;
    uint64_t active_catalog_epoch;
    uint64_t active_radio_epoch;
    wallpaper_io_catalog_invalidation_t catalog_invalidation;
    wallpaper_io_reset_guard_t reset_guard;
    wallpaper_io_shutdown_guard_t shutdown_guard;
    uint32_t transfer_window_first_offset;
    uint16_t transfer_window_frames;
    UBaseType_t transfer_window_queue_watermark;
    int64_t transfer_window_flash_start_us;
    int64_t transfer_window_flash_end_us;
    int64_t last_append_start_us;
    int64_t last_append_end_us;
    bool spiffs_mounted;
    bool legacy_nvs_open;
    bool repository_nvs_open;
    bool auth_nvs_open;
    bool persistence_available;
    bool transport_initialized;
    bool worker_exit_observed;
    bool radio_stop_pending;
    bool radio_start_compensation_pending;
    bool shutdown_teardown_started;
    bool start_cleanup_pending;
    bool started;
} wallpaper_io_worker_t;

static wallpaper_io_worker_t s_worker;
static SemaphoreHandle_t s_lifecycle_lock;
static _Atomic uintptr_t s_worker_task_identity;
static portMUX_TYPE s_lifecycle_init_lock =
    (portMUX_TYPE)portMUX_INITIALIZER_UNLOCKED;

static task_wallpaper_delete_result_code_t map_delete_result(
    wallpaper_repository_delete_result_t result)
{
    switch (result) {
    case WALLPAPER_REPOSITORY_DELETE_OK:
        return TASK_WALLPAPER_DELETE_RESULT_OK;
    case WALLPAPER_REPOSITORY_DELETE_NOT_FOUND:
        return TASK_WALLPAPER_DELETE_RESULT_NOT_FOUND;
    case WALLPAPER_REPOSITORY_DELETE_STORAGE_IO:
        return TASK_WALLPAPER_DELETE_RESULT_STORAGE_IO;
    default:
        return TASK_WALLPAPER_DELETE_RESULT_STORAGE_IO;
    }
}

static esp_err_t ensure_lifecycle_lock(void)
{
    portENTER_CRITICAL(&s_lifecycle_init_lock);
    const SemaphoreHandle_t existing = s_lifecycle_lock;
    portEXIT_CRITICAL(&s_lifecycle_init_lock);
    if (existing != NULL) {
        return ESP_OK;
    }
    SemaphoreHandle_t candidate = xSemaphoreCreateMutex();
    if (candidate == NULL) {
        return ESP_ERR_NO_MEM;
    }
    portENTER_CRITICAL(&s_lifecycle_init_lock);
    if (s_lifecycle_lock == NULL) {
        s_lifecycle_lock = candidate;
        candidate = NULL;
    }
    portEXIT_CRITICAL(&s_lifecycle_init_lock);
    if (candidate != NULL) {
        vSemaphoreDelete(candidate);
    }
    return ESP_OK;
}

static uint64_t now_seconds(void)
{
    return (uint64_t)esp_timer_get_time() / UINT64_C(1000000);
}

static uint64_t now_milliseconds(void)
{
    const int64_t now_us = esp_timer_get_time();
    return now_us < 0 ? 0U : (uint64_t)now_us / UINT64_C(1000);
}

static uint16_t repository_count(const wallpaper_io_worker_t *worker)
{
    const size_t count =
        wallpaper_repository_total_count(&worker->repository);
    return count > UINT16_MAX ? UINT16_MAX : (uint16_t)count;
}

static uint16_t repository_capacity(const wallpaper_io_worker_t *worker)
{
    const size_t capacity =
        WALLPAPER_REPOSITORY_BUILTIN_COUNT +
        worker->repository_config.custom_capacity;
    return capacity > UINT16_MAX ? UINT16_MAX : (uint16_t)capacity;
}

static uint16_t storage_repository_count(void *ctx)
{
    return repository_count(ctx);
}

static bool storage_stream_close(void *ctx)
{
    wallpaper_io_worker_t *worker = ctx;
    return eebadge_directory_blob_stream_close(
        &worker->upload_stream);
}

static bool storage_stream_open(
    void *ctx, const char *key, uint32_t total_length)
{
    wallpaper_io_worker_t *worker = ctx;
    return eebadge_directory_blob_stream_open(
        &worker->upload_stream, &worker->spiffs.directory,
        key, total_length);
}

static bool storage_stream_append(
    void *ctx, uint32_t offset,
    const uint8_t *bytes, uint16_t length)
{
    wallpaper_io_worker_t *worker = ctx;
    return eebadge_directory_blob_stream_append(
        &worker->upload_stream, offset, bytes, length);
}

static bool storage_stream_sync(void *ctx)
{
    wallpaper_io_worker_t *worker = ctx;
    return eebadge_directory_blob_stream_sync(
        &worker->upload_stream);
}

static bool storage_stream_read(
    void *ctx, uint32_t offset, uint8_t *bytes, size_t length)
{
    wallpaper_io_worker_t *worker = ctx;
    return eebadge_directory_blob_stream_read(
        &worker->upload_stream, offset, bytes, length);
}

static void initialize_storage_adapter(
    wallpaper_io_worker_t *worker)
{
    worker->storage_adapter = (wallpaper_io_storage_adapter_t){
        .repository = &worker->repository,
        .blobs = &worker->blobs,
        .catalog_invalidation = &worker->catalog_invalidation,
        .last_error = &worker->last_storage_error,
        .staging_key = WALLPAPER_IO_UPLOAD_KEY,
        .close = storage_stream_close,
        .open = storage_stream_open,
        .append = storage_stream_append,
        .sync = storage_stream_sync,
        .read = storage_stream_read,
        .stream_ctx = worker,
    };
}

static bool storage_begin(
    void *ctx, uint32_t transfer_id, uint32_t total_length,
    const uint8_t sha256[WALLPAPER_SHA256_BYTES])
{
    (void)transfer_id;
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_io_storage_begin_adapter(
        &worker->storage_adapter, total_length, sha256,
        task_wallpaper_selected_item_id(worker->business));
}

static bool storage_append(
    void *ctx, uint32_t offset,
    const uint8_t *bytes, uint16_t length)
{
    wallpaper_io_worker_t *worker = ctx;
    worker->last_append_start_us = esp_timer_get_time();
    const bool appended = wallpaper_io_storage_append_adapter(
        &worker->storage_adapter, offset, bytes, length);
    worker->last_append_end_us = esp_timer_get_time();
    return appended;
}

static bool storage_sync(void *ctx)
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_io_storage_sync_adapter(
        &worker->storage_adapter);
}

static size_t storage_read(
    void *ctx, uint32_t offset, uint8_t *bytes, size_t length)
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_io_storage_read_adapter(
        &worker->storage_adapter, offset, bytes, length);
}

static size_t animation_source_read_at(
    void *ctx, uint32_t offset, uint8_t *bytes, size_t length)
{
    const int64_t started_us = esp_timer_get_time();
    const size_t read = storage_read(ctx, offset, bytes, length);
    const int64_t completed_us = esp_timer_get_time();
    ESP_LOGI(
        "wallpaper_io",
        "EEBADGE_ANIM_VALIDATE_READ offset=%" PRIu32
        " requested=%u read=%u read_us=%" PRId64,
        offset, (unsigned)length, (unsigned)read,
        completed_us - started_us);
    vTaskDelay(1U);
    return read;
}

static void *animation_allocate(
    void *ctx, size_t bytes, bool psram)
{
    (void)ctx;
    return psram
               ? heap_caps_malloc(
                     bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
               : malloc(bytes);
}

static void animation_release(void *ctx, void *memory, bool psram)
{
    (void)ctx;
    if (psram) {
        heap_caps_free(memory);
    } else {
        free(memory);
    }
}

static wallpaper_media_validation_result_t validate_media(
    void *ctx, const wallpaper_commit_metadata_t *metadata)
{
    wallpaper_io_worker_t *worker = ctx;
    if (worker == NULL) {
        return WALLPAPER_MEDIA_INTERNAL;
    }
    const wallpaper_animation_source_t source = {
        .read_at = animation_source_read_at,
        .ctx = worker,
        .length = metadata->total_length,
    };
    const int64_t started_us = esp_timer_get_time();
    ESP_LOGI(
        "wallpaper_io",
        "EEBADGE_ANIM_VALIDATE_BEGIN bytes=%" PRIu32 " frames=%u",
        metadata->total_length, (unsigned)metadata->frame_count);
    const wallpaper_media_validation_result_t result =
        wallpaper_io_validate_animation(
        metadata, &source, animation_allocate, animation_release, NULL,
        wallpaper_animation_validate);
    ESP_LOGI(
        "wallpaper_io",
        "EEBADGE_ANIM_VALIDATE_END result=%u elapsed_us=%" PRId64,
        (unsigned)result, esp_timer_get_time() - started_us);
    return result;
}

static void storage_cooperate(void *ctx)
{
    (void)ctx;
    vTaskDelay(1U);
}

static wallpaper_transfer_storage_commit_result_t storage_commit(
    void *ctx, const wallpaper_commit_metadata_t *metadata,
    uint32_t *item_id)
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_io_storage_commit_adapter(
        &worker->storage_adapter, metadata, item_id);
}

static bool storage_abort(void *ctx)
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_io_storage_abort_adapter(
        &worker->storage_adapter);
}

static wallpaper_transfer_storage_error_t storage_last_error(void *ctx)
{
    wallpaper_io_worker_t *worker = ctx;
    return worker->last_storage_error;
}

static wallpaper_transfer_storage_port_t storage_port(
    wallpaper_io_worker_t *worker)
{
    initialize_storage_adapter(worker);
    return (wallpaper_transfer_storage_port_t){
        .begin = storage_begin,
        .append = storage_append,
        .sync = storage_sync,
        .read = storage_read,
        .cooperate = storage_cooperate,
        .commit = storage_commit,
        .abort = storage_abort,
        .last_error = storage_last_error,
        .repository_count = storage_repository_count,
        .ctx = worker,
    };
}

static bool publish_catalog_result(
    wallpaper_io_worker_t *worker,
    task_wallpaper_worker_result_t *result)
{
    result->catalog_epoch = worker->active_catalog_epoch;
    return worker->active_catalog_epoch != 0U &&
           task_wallpaper_enqueue_worker_result(
               worker->business, result);
}

static bool emit_catalog_invalidation_result(
    void *ctx, wallpaper_io_catalog_invalidation_reason_t reason,
    uint32_t catalog_revision)
{
    wallpaper_io_worker_t *worker = ctx;
    task_wallpaper_worker_result_t result = {
        .type = TASK_WALLPAPER_RESULT_CATALOG_INVALIDATED,
        .payload.catalog_invalidation = {
            .reason = reason ==
                    WALLPAPER_IO_CATALOG_INVALIDATED_FACTORY_RESET
                ? TASK_WALLPAPER_CATALOG_INVALIDATED_FACTORY_RESET
                : reason == WALLPAPER_IO_CATALOG_INVALIDATED_COMMIT
                      ? TASK_WALLPAPER_CATALOG_INVALIDATED_COMMIT
                      : TASK_WALLPAPER_CATALOG_INVALIDATED_RESERVE_EVICTION,
            .catalog_revision = catalog_revision,
        },
    };
    return publish_catalog_result(worker, &result);
}

static bool publish_catalog_invalidation(
    wallpaper_io_worker_t *worker)
{
    return wallpaper_io_catalog_invalidation_publish(
        &worker->catalog_invalidation,
        emit_catalog_invalidation_result, worker);
}

static bool publish_radio_result(
    wallpaper_io_worker_t *worker,
    task_wallpaper_worker_result_t *result)
{
    result->radio_epoch = worker->active_radio_epoch;
    return worker->active_radio_epoch != 0U &&
           task_wallpaper_enqueue_worker_result(
               worker->business, result);
}

static void publish_ble_state(
    wallpaper_io_worker_t *worker, uint8_t lifecycle,
    uint8_t status, uint16_t error, const char *passkey,
    uint16_t rebind_error_code, uint8_t rebind_state,
    uint8_t rebind_seconds_remaining)
{
    task_wallpaper_worker_result_t result = {
        .type = TASK_WALLPAPER_RESULT_BLE_STATUS,
        .payload.ble = {
            .lifecycle = lifecycle,
            .status = status,
            .error_code = error,
            .rebind_error_code = rebind_error_code,
            .rebind_state = rebind_state,
            .rebind_seconds_remaining = rebind_seconds_remaining,
        },
    };
    if (passkey != NULL) {
        (void)snprintf(
            result.payload.ble.passkey_text,
            sizeof(result.payload.ble.passkey_text), "%s", passkey);
    }
    (void)publish_radio_result(worker, &result);
}

static void publish_transfer_state(
    wallpaper_io_worker_t *worker,
    const wallpaper_status_frame_t *status)
{
    const bool transfer_active =
        status->state == WALLPAPER_STATE_RECEIVING ||
        status->state == WALLPAPER_STATE_VERIFYING;
    task_wallpaper_worker_result_t result = {
        .type = TASK_WALLPAPER_RESULT_TRANSFER_STATUS,
        .payload.transfer = {
            .received_bytes =
                transfer_active ? status->next_offset : 0U,
            .total_bytes = wallpaper_io_transfer_total_bytes(
                &worker->transfer, status),
            .error_code = status->error_code,
        },
    };
    (void)publish_radio_result(worker, &result);
    wallpaper_io_catalog_committed_status_complete(
        status,
        wallpaper_repository_catalog_revision(&worker->repository),
        &worker->catalog_invalidation,
        emit_catalog_invalidation_result, worker);
}

static bool publish_wire_status(
    wallpaper_io_worker_t *worker,
    const wallpaper_status_frame_t *status)
{
    uint8_t bytes[WALLPAPER_STATUS_FRAME_BYTES];
    const size_t length = wallpaper_protocol_encode_status(
        status, bytes, sizeof(bytes));
    if (length != sizeof(bytes)) {
        return false;
    }
    return wallpaper_ble_transport_publish_status(
        &worker->transport, bytes, length);
}

static bool publish_idle_status(
    wallpaper_io_worker_t *worker, bool negotiated_session)
{
    const wallpaper_status_frame_t status = wallpaper_io_ready_status(
        &worker->transfer, negotiated_session, repository_count(worker),
        repository_capacity(worker));
    uint8_t bytes[WALLPAPER_STATUS_FRAME_BYTES];
    _Static_assert(
        WALLPAPER_STATUS_FRAME_BYTES == 32U,
        "Wallpaper v1 Status must remain exactly 32 bytes");
    const size_t length = wallpaper_protocol_encode_status(
        &status, bytes, sizeof(bytes));
    if (length != WALLPAPER_STATUS_FRAME_BYTES) {
        return false;
    }
    return wallpaper_ble_transport_publish_status(
        &worker->transport, bytes, length);
}

static bool refresh_storage_info(wallpaper_io_worker_t *worker)
{
    if (worker == NULL || worker->business == NULL ||
        !worker->transport_initialized) {
        return false;
    }
    const wallpaper_repository_space_t space =
        wallpaper_repository_space(
            &worker->repository,
            task_wallpaper_selected_item_id(worker->business));
    const wallpaper_storage_info_t info = {
        .total_bytes = space.total_bytes,
        .used_bytes = space.used_bytes,
        .free_bytes = space.free_bytes,
        .reclaimable_bytes = space.reclaimable_bytes,
        .max_acceptable_bytes = space.max_acceptable_bytes,
        .reserve_bytes = WALLPAPER_REPOSITORY_RESERVE_BYTES,
        .staging_expected_bytes = space.staging_expected_bytes,
        .committed_blob_bytes = space.committed_blob_bytes,
        .generation = space.generation,
        .custom_count = space.item_count,
        .custom_limit = space.item_limit,
        .geometry_valid = space.geometry_valid,
        .reservation_active = space.reservation_active,
        .cleanup_pending = space.cleanup_pending,
    };
    uint8_t bytes[WALLPAPER_STORAGE_INFO_BYTES];
    const size_t length = wallpaper_protocol_encode_storage_info(
        &info, bytes, sizeof(bytes));
    if (length != sizeof(bytes)) {
        return false;
    }
    return wallpaper_ble_transport_publish_storage_info(
        &worker->transport, bytes, length);
}

static bool upload_storage_ready_for_advertising(
    wallpaper_io_worker_t *worker)
{
    if (worker == NULL || !worker->spiffs_mounted ||
        worker->transfer.staging_live ||
        worker->repository.reservation_active) {
        ESP_LOGE(
            "wallpaper_io",
            "EEBADGE_UPLOAD_STORAGE_BLOCKED staging_live=%u reservation=%u",
            worker != NULL && worker->transfer.staging_live ? 1U : 0U,
            worker != NULL && worker->repository.reservation_active
                ? 1U : 0U);
        return false;
    }
    if (!eebadge_directory_blob_stream_close(&worker->upload_stream)) {
        ESP_LOGE("wallpaper_io", "EEBADGE_UPLOAD_STORAGE_CLOSE_FAILED");
        return false;
    }
    /* wp_upload.tmp is never a manifest key; do not unlink any other key. */
    if (!eebadge_blob_remove(&worker->blobs, WALLPAPER_IO_UPLOAD_KEY)) {
        ESP_LOGE("wallpaper_io", "EEBADGE_UPLOAD_STORAGE_TEMP_REMOVE_FAILED");
        return false;
    }
    eebadge_blob_space_t before = {0};
    if (!eebadge_blob_space(&worker->blobs, &before) ||
        before.used_bytes > before.total_bytes) {
        ESP_LOGE("wallpaper_io", "EEBADGE_UPLOAD_STORAGE_INFO_FAILED");
        return false;
    }
    const bool ready = wallpaper_io_conservative_upload_capacity(
        before.total_bytes, before.used_bytes,
        WALLPAPER_IO_REQUIRED_WRITABLE_BYTES);
    ESP_LOGI(
        "wallpaper_io",
        "EEBADGE_UPLOAD_STORAGE_GATE ready=%u total_bytes=%" PRIu64
        " used_bytes=%" PRIu64 " reported_free_bytes=%" PRIu64
        " reliable_free_bytes=%" PRIu64 " required_bytes=%u",
        ready ? 1U : 0U, before.total_bytes, before.used_bytes,
        before.total_bytes - before.used_bytes,
        before.used_bytes <= before.total_bytes - before.total_bytes / 4U
            ? before.total_bytes - before.total_bytes / 4U -
                  before.used_bytes
            : 0U,
        (unsigned)WALLPAPER_IO_REQUIRED_WRITABLE_BYTES);
    (void)refresh_storage_info(worker);
    return ready;
}

typedef struct {
    wallpaper_io_worker_t *worker;
    const task_wallpaper_worker_command_t *command;
} radio_start_context_t;

static uint32_t radio_start_random(void *ctx)
{
    (void)ctx;
    return esp_random();
}

static bool radio_start_is_current(void *ctx)
{
    const radio_start_context_t *start = ctx;
    return task_wallpaper_radio_epoch_is_current(
        start->worker->business, start->command->radio_epoch);
}

static void rebind_radio_start_before_advertising(void *ctx)
{
    /* Test seam for the close-between-check-and-advertise interleaving. */
    (void)ctx;
}

static void radio_start_before_advertising(void *ctx)
{
    const radio_start_context_t *start = ctx;
    wallpaper_io_playback_session_replace(&start->worker->transfer);
    (void)refresh_storage_info(start->worker);
    (void)publish_idle_status(start->worker, false);
}

static bool radio_start_advertising(
    void *ctx, bool pairing, uint32_t passkey,
    uint64_t session_epoch)
{
    const radio_start_context_t *start = ctx;
    return wallpaper_ble_transport_start_advertising(
        &start->worker->transport, pairing, passkey, session_epoch);
}

static void radio_start_stop_advertising(void *ctx)
{
    const radio_start_context_t *start = ctx;
    wallpaper_ble_transport_stop_advertising(
        &start->worker->transport);
}

static wallpaper_io_radio_start_port_t radio_start_port(
    radio_start_context_t *start)
{
    return (wallpaper_io_radio_start_port_t){
        .ctx = start,
        .random = radio_start_random,
        .is_current = radio_start_is_current,
        .before_advertising = radio_start_before_advertising,
        .start_advertising = radio_start_advertising,
        .stop_advertising = radio_start_stop_advertising,
    };
}

static void publish_transfer_result(
    wallpaper_io_worker_t *worker,
    const wallpaper_transfer_result_t *result)
{
    const bool published = publish_wire_status(
        worker, &result->status);
    if (published && result->status_ready &&
        result->grant_token != 0U) {
        (void)wallpaper_transfer_service_status_published(
            &worker->transfer, result->grant_token,
            result->status.transfer_id,
            result->status.next_offset);
    }
    publish_transfer_state(worker, &result->status);
}

static wallpaper_transfer_peer_t transfer_peer(
    const wallpaper_ble_event_t *event)
{
    wallpaper_transfer_peer_t peer = {
        .authenticated =
            event->security.encrypted &&
            event->security.authenticated &&
            event->security.bonded &&
            event->security.secure_connections,
        .identity_length = event->peer.length,
    };
    memcpy(peer.identity, event->peer.bytes, event->peer.length);
    return peer;
}

static void publish_delete_busy(
    wallpaper_io_worker_t *worker,
    bool request_header_recognized,
    const wallpaper_frame_header_t *request_header)
{
    const wallpaper_status_frame_t status = wallpaper_io_local_error_status(
        &worker->transfer, request_header_recognized, request_header,
        WALLPAPER_ERROR_BUSY, repository_count(worker),
        repository_capacity(worker));
    (void)publish_wire_status(worker, &status);
    publish_transfer_state(worker, &status);
}

static bool acquire_or_hold_transfer_owner(
    wallpaper_io_worker_t *worker)
{
    const task_wallpaper_io_owner_t owner =
        task_wallpaper_io_owner(worker->business);
    if (owner == TASK_WALLPAPER_IO_OWNER_TRANSFER) {
        return true;
    }
    return owner == TASK_WALLPAPER_IO_OWNER_IDLE &&
           task_wallpaper_try_acquire_transfer(worker->business);
}

static void release_transfer_owner_if_no_staging(
    wallpaper_io_worker_t *worker)
{
    if (worker != NULL && worker->business != NULL &&
        !worker->transfer.staging_live) {
        (void)task_wallpaper_release_transfer(worker->business);
    }
}

static bool rebind_snapshot_owner_bond(
    void *ctx, wallpaper_owner_identity_t owner,
    wallpaper_rebind_journal_record_t *snapshot)
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_ble_transport_snapshot_bond(
        &worker->transport, owner, snapshot);
}

static bool rebind_delete_identity_bond(
    void *ctx, wallpaper_owner_identity_t identity)
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_ble_transport_delete_bond(
        &worker->transport, identity);
}

static bool rebind_restore_snapshot(
    void *ctx, const wallpaper_rebind_journal_record_t *snapshot)
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_ble_transport_restore_bond(
        &worker->transport, snapshot);
}

static bool rebind_candidate_bond_exists(
    void *ctx, wallpaper_owner_identity_t identity)
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_ble_transport_bond_exists(
        &worker->transport, identity);
}

static bool rebind_authorize_candidate(
    void *ctx, wallpaper_owner_identity_t identity,
    wallpaper_rebind_authorize_context_t context)
{
    wallpaper_io_worker_t *worker = ctx;
    if (context == WALLPAPER_REBIND_AUTHORIZE_BOOT_FORWARD) {
        return wallpaper_owner_store_matches(
            &worker->owner_store, identity);
    }
    if (context != WALLPAPER_REBIND_AUTHORIZE_RUNTIME_CONNECTION) {
        return false;
    }
    const wallpaper_rebind_candidate_t *candidate =
        &worker->rebind.transaction_candidate;
    if (!wallpaper_io_rebind_identity_equal(
            candidate->peer, identity)) {
        return false;
    }
    return wallpaper_ble_transport_authorize_connection(
        &worker->transport, candidate->connection_handle,
        candidate->connection_incarnation, candidate->peer, true);
}

static bool rebind_deauthorize_candidate(
    void *ctx, const wallpaper_rebind_candidate_t *candidate)
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_ble_transport_deauthorize_candidate(
        &worker->transport, candidate);
}

static bool rebind_candidate_is_current(
    void *ctx, const wallpaper_rebind_candidate_t *candidate)
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_ble_transport_candidate_is_current(
        &worker->transport, candidate);
}

static bool rebind_arm_passkey(
    void *ctx, const wallpaper_rebind_candidate_t *candidate,
    const uint8_t nonce[WALLPAPER_REBIND_NONCE_BYTES],
    uint32_t passkey, uint64_t deadline_ms)
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_ble_transport_set_candidate_passkey(
        &worker->transport, candidate, nonce, passkey, deadline_ms);
}

static bool rebind_migrate_candidate_identity(
    void *ctx,
    const wallpaper_rebind_candidate_t *current_candidate,
    const wallpaper_rebind_candidate_t *resolved_candidate)
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_ble_transport_migrate_candidate_identity(
        &worker->transport, current_candidate, resolved_candidate);
}

static void rebind_clear_passkey(void *ctx)
{
    wallpaper_io_worker_t *worker = ctx;
    wallpaper_ble_transport_clear_candidate_passkey(
        &worker->transport);
}

static bool rebind_abort_staging(void *ctx)
{
    wallpaper_io_worker_t *worker = ctx;
    if (!wallpaper_transfer_service_abort_staging_only(
            &worker->transfer)) {
        return false;
    }
    release_transfer_owner_if_no_staging(worker);
    const bool refreshed = refresh_storage_info(worker);
    return refreshed;
}

static bool rebind_reconcile_owner_bonds(
    void *ctx, bool owner_present, wallpaper_owner_identity_t owner)
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_ble_transport_reconcile_owner_bonds(
        &worker->transport, owner_present, owner);
}

static void rebind_disconnect_candidate(
    void *ctx, const wallpaper_rebind_candidate_t *candidate)
{
    wallpaper_io_worker_t *worker = ctx;
    wallpaper_io_rebind_request_disconnect(
        &worker->rebind_worker, candidate);
}

static wallpaper_rebind_ports_t rebind_service_ports(
    wallpaper_io_worker_t *worker)
{
    return (wallpaper_rebind_ports_t){
        .snapshot_owner_bond = rebind_snapshot_owner_bond,
        .delete_identity_bond = rebind_delete_identity_bond,
        .restore_snapshot = rebind_restore_snapshot,
        .candidate_bond_exists = rebind_candidate_bond_exists,
        .authorize_candidate = rebind_authorize_candidate,
        .deauthorize_candidate = rebind_deauthorize_candidate,
        .candidate_is_current = rebind_candidate_is_current,
        .arm_passkey = rebind_arm_passkey,
        .migrate_candidate_identity = rebind_migrate_candidate_identity,
        .clear_passkey = rebind_clear_passkey,
        .abort_staging = rebind_abort_staging,
        .reconcile_owner_bonds = rebind_reconcile_owner_bonds,
        .disconnect_candidate = rebind_disconnect_candidate,
        .ctx = worker,
    };
}

static wallpaper_ble_advertising_result_t rebind_worker_start_advertising(
    void *ctx, bool pairing_enabled, uint32_t passkey,
    uint64_t session_epoch)
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_ble_transport_start_advertising(
        &worker->transport, pairing_enabled, passkey, session_epoch);
}

static wallpaper_ble_advertising_result_t rebind_worker_advertising_status(
    void *ctx)
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_ble_transport_advertising_status(
        &worker->transport);
}

static bool rebind_worker_stop_advertising(void *ctx)
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_ble_transport_stop_advertising(
        &worker->transport);
}

static bool rebind_worker_begin_stop(
    void *ctx, uint64_t session_epoch)
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_ble_transport_begin_stop(
        &worker->transport, session_epoch);
}

static void rebind_worker_authorize_connection(
    void *ctx, const wallpaper_rebind_candidate_t *candidate,
    bool authorized)
{
    wallpaper_io_worker_t *worker = ctx;
    wallpaper_ble_transport_authorize_connection(
        &worker->transport, candidate->connection_handle,
        candidate->connection_incarnation, candidate->peer, authorized);
}

static bool rebind_worker_initiate_security(
    void *ctx, const wallpaper_rebind_candidate_t *candidate)
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_ble_transport_initiate_security(
        &worker->transport, candidate);
}

static bool rebind_worker_mark_repeat_pairing_ready(
    void *ctx, const wallpaper_rebind_candidate_t *candidate)
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_ble_transport_mark_repeat_pairing_ready(
        &worker->transport, candidate);
}

static bool rebind_worker_publish_status(
    void *ctx, const wallpaper_rebind_candidate_t *candidate,
    const uint8_t bytes[WALLPAPER_REBIND_STATUS_BYTES])
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_ble_transport_publish_rebind_status(
        &worker->transport, candidate, bytes);
}

static bool rebind_worker_disconnect_candidate(
    void *ctx, const wallpaper_rebind_candidate_t *candidate)
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_ble_transport_disconnect_candidate(
        &worker->transport, candidate);
}

static bool rebind_worker_acknowledge_disconnect(
    void *ctx, const wallpaper_rebind_candidate_t *candidate)
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_ble_transport_acknowledge_disconnect_recovery(
        &worker->transport, candidate);
}

static bool rebind_worker_acknowledge_disconnect_for_stop(
    void *ctx, const wallpaper_rebind_candidate_t *candidate)
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_ble_transport_acknowledge_disconnect_for_stop(
        &worker->transport, candidate);
}

static bool rebind_worker_disconnect_recovery_released(
    void *ctx, const wallpaper_rebind_candidate_t *candidate)
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_ble_transport_disconnect_recovery_released(
        &worker->transport, candidate);
}

static wallpaper_io_rebind_stop_status_t
rebind_worker_disconnect_stop_status(
    void *ctx, const wallpaper_rebind_candidate_t *candidate,
    wallpaper_rebind_candidate_t *replacement)
{
    wallpaper_io_worker_t *worker = ctx;
    const wallpaper_ble_disconnect_stop_status_t status =
        wallpaper_ble_transport_disconnect_stop_status(
            &worker->transport, candidate, replacement);
    if (status == WALLPAPER_BLE_DISCONNECT_STOP_RECONNECT) {
        return WALLPAPER_IO_REBIND_STOP_RECONNECT;
    }
    if (status == WALLPAPER_BLE_DISCONNECT_STOP_QUIESCENT) {
        return WALLPAPER_IO_REBIND_STOP_QUIESCENT;
    }
    return WALLPAPER_IO_REBIND_STOP_BLOCKED;
}

static void rebind_worker_clear_candidate(void *ctx)
{
    wallpaper_io_worker_t *worker = ctx;
    wallpaper_ble_transport_clear_candidate_passkey(
        &worker->transport);
}

static uint32_t rebind_worker_random32(void *ctx)
{
    (void)ctx;
    return esp_random();
}

static bool rebind_worker_candidate_is_current(
    void *ctx, const wallpaper_rebind_candidate_t *candidate)
{
    wallpaper_io_worker_t *worker = ctx;
    if (candidate == NULL || !worker->rebind_worker.connected ||
        !wallpaper_io_rebind_candidate_equal(
            &worker->rebind_worker.connected_candidate, candidate)) {
        return false;
    }
    return wallpaper_ble_transport_candidate_is_live(
        &worker->transport, candidate);
}

static bool rebind_worker_rebind_request_pending(
    void *ctx, const wallpaper_rebind_candidate_t *candidate)
{
    wallpaper_io_worker_t *worker = ctx;
    return wallpaper_ble_transport_rebind_request_pending(
        &worker->transport, candidate);
}

static bool rebind_worker_candidate_ui_is_eligible(
    void *ctx, const wallpaper_rebind_candidate_t *candidate)
{
    wallpaper_io_worker_t *worker = ctx;
    if (rebind_worker_candidate_is_current(ctx, candidate)) {
        return true;
    }
    if (candidate == NULL) {
        return false;
    }
    wallpaper_ble_event_t event = {
        .type = WALLPAPER_BLE_EVENT_DISCONNECTED,
        .connection_handle = candidate->connection_handle,
        .session_epoch = candidate->session_epoch,
        .connection_incarnation = candidate->connection_incarnation,
        .transport_generation = candidate->transport_generation,
        .peer = candidate->peer,
    };
    if (!wallpaper_ble_transport_event_is_current(
            &worker->transport, &event)) {
        return false;
    }

    bool replacement_is_current = false;
    portENTER_CRITICAL(&worker->transport.candidate_lock);
    if (worker->transport.live_connection_candidate_valid &&
        !wallpaper_io_rebind_candidate_equal(
            &worker->transport.live_connection_candidate,
            candidate)) {
        replacement_is_current = true;
    }
    if (worker->transport.queued_connected_candidate_valid &&
        !wallpaper_io_rebind_candidate_equal(
            &worker->transport.queued_connected_candidate,
            candidate)) {
        replacement_is_current = true;
    }
    portEXIT_CRITICAL(&worker->transport.candidate_lock);
    return !replacement_is_current;
}

static void rebind_worker_publish_ui(
    void *ctx, const wallpaper_rebind_status_t *status,
    const char passkey[7], wallpaper_io_rebind_ui_state_t rebind_state)
{
    wallpaper_io_worker_t *worker = ctx;
    uint8_t ui_status = APP_UI_WALLPAPER_BLE_STATUS_ADVERTISING;
    uint16_t error = APP_UI_WALLPAPER_ERROR_NONE;
    if (status->state == WALLPAPER_REBIND_STATE_ARMED) {
        ui_status = APP_UI_WALLPAPER_BLE_STATUS_PAIRING;
    } else if (status->state == WALLPAPER_REBIND_STATE_SUCCEEDED ||
               (status->state == WALLPAPER_REBIND_STATE_IDLE &&
                worker->rebind_worker.connected_owner)) {
        ui_status = APP_UI_WALLPAPER_BLE_STATUS_READY;
    } else if (status->state == WALLPAPER_REBIND_STATE_ERROR) {
        ui_status = APP_UI_WALLPAPER_BLE_STATUS_ERROR;
        error = APP_UI_WALLPAPER_ERROR_INTERNAL;
    }
    publish_ble_state(
        worker, APP_UI_WALLPAPER_BLE_ACTIVE, ui_status, error,
        rebind_state == WALLPAPER_IO_REBIND_UI_ARMED ||
                rebind_state == WALLPAPER_IO_REBIND_UI_PAIRING
            ? passkey
            : "",
        (uint16_t)status->error, (uint8_t)rebind_state,
        status->remaining_seconds > UINT8_MAX
            ? UINT8_MAX
            : (uint8_t)status->remaining_seconds);
    if (status->state == WALLPAPER_REBIND_STATE_SUCCEEDED ||
        (status->state == WALLPAPER_REBIND_STATE_IDLE &&
         worker->rebind_worker.connected_owner)) {
        (void)publish_idle_status(worker, true);
    }
}

static wallpaper_io_rebind_worker_ports_t rebind_worker_ports(
    wallpaper_io_worker_t *worker)
{
    return (wallpaper_io_rebind_worker_ports_t){
        .start_advertising = rebind_worker_start_advertising,
        .advertising_status = rebind_worker_advertising_status,
        .stop_advertising = rebind_worker_stop_advertising,
        .begin_stop = rebind_worker_begin_stop,
        .authorize_connection = rebind_worker_authorize_connection,
        .initiate_security = rebind_worker_initiate_security,
        .mark_repeat_pairing_ready =
            rebind_worker_mark_repeat_pairing_ready,
        .publish_rebind_status = rebind_worker_publish_status,
        .disconnect_candidate = rebind_worker_disconnect_candidate,
        .acknowledge_disconnect = rebind_worker_acknowledge_disconnect,
        .acknowledge_disconnect_for_stop =
            rebind_worker_acknowledge_disconnect_for_stop,
        .disconnect_recovery_released =
            rebind_worker_disconnect_recovery_released,
        .disconnect_stop_status =
            rebind_worker_disconnect_stop_status,
        .clear_candidate = rebind_worker_clear_candidate,
        .random32 = rebind_worker_random32,
        .candidate_is_current = rebind_worker_candidate_is_current,
        .rebind_request_pending =
            rebind_worker_rebind_request_pending,
        .candidate_ui_is_eligible =
            rebind_worker_candidate_ui_is_eligible,
        .publish_ui = rebind_worker_publish_ui,
        .ctx = worker,
    };
}

static void close_transfer_and_release(
    wallpaper_io_worker_t *worker)
{
    if (worker == NULL) {
        return;
    }
    (void)wallpaper_transfer_service_close(&worker->transfer);
    release_transfer_owner_if_no_staging(worker);
    (void)refresh_storage_info(worker);
}

static void poll_transfer_cleanup(
    wallpaper_io_worker_t *worker)
{
    if (worker == NULL) {
        return;
    }
    const bool staging_was_live = worker->transfer.staging_live;
    const wallpaper_status_frame_t status =
        wallpaper_transfer_service_poll(
            &worker->transfer, now_seconds());
    release_transfer_owner_if_no_staging(worker);
    const bool publishes_async_terminal =
        status.error_code == WALLPAPER_ERROR_TIMEOUT ||
        (status.opcode == WALLPAPER_OP_ABORTED &&
         status.state == WALLPAPER_STATE_ABORTED &&
         status.error_code == WALLPAPER_ERROR_NONE);
    if (publishes_async_terminal) {
        (void)publish_wire_status(worker, &status);
        publish_transfer_state(worker, &status);
    }
    if (wallpaper_io_transfer_cleanup_requires_refresh(
            staging_was_live, &worker->transfer, &status)) {
        (void)refresh_storage_info(worker);
    }
}

static bool commit_event_publish_wire(
    void *ctx, const wallpaper_status_frame_t *status)
{
    return publish_wire_status(ctx, status);
}

static void commit_event_publish_transfer(
    void *ctx, const wallpaper_status_frame_t *status)
{
    publish_transfer_state(ctx, status);
}

static void commit_event_finalize(void *ctx)
{
    release_transfer_owner_if_no_staging(ctx);
}

static bool commit_event_refresh(void *ctx)
{
    return refresh_storage_info(ctx);
}

static void reset_transfer_window_diagnostics(
    wallpaper_io_worker_t *worker)
{
    worker->transfer_window_first_offset = 0U;
    worker->transfer_window_frames = 0U;
    worker->transfer_window_queue_watermark = 0U;
    worker->transfer_window_flash_start_us = 0;
    worker->transfer_window_flash_end_us = 0;
}

static void handle_control_frame(
    wallpaper_io_worker_t *worker,
    const wallpaper_ble_event_t *event)
{
    wallpaper_control_frame_t frame;
    const wallpaper_protocol_result_t decode =
        wallpaper_protocol_decode_control(
            event->frame, event->frame_length, &frame);
    if (decode != WALLPAPER_PROTOCOL_OK) {
        const wallpaper_status_frame_t status =
            wallpaper_io_decoder_error_status(
                &worker->transfer, event->wire_header_recognized,
                &event->wire_header, decode,
                repository_count(worker), repository_capacity(worker));
        (void)publish_wire_status(worker, &status);
        publish_transfer_state(worker, &status);
        (void)refresh_storage_info(worker);
        return;
    }
    ESP_LOGI(
        "wallpaper_io",
        "EEBADGE_BLE_CONTROL opcode=0x%02x version=%u transfer_id=%" PRIu32
        " wallpaper_open=%u staging_live=%u active_radio_epoch=%" PRIu64
        " transport_epoch=%" PRIu64,
        (unsigned)frame.opcode, (unsigned)frame.version,
        frame.transfer_id, worker->transfer.wallpaper_open ? 1U : 0U,
        worker->transfer.staging_live ? 1U : 0U,
        worker->active_radio_epoch,
        worker->rebind_worker.active_session_epoch);
    if (frame.opcode == WALLPAPER_OP_QUERY &&
        frame.version == WALLPAPER_PROTOCOL_VERSION_V2 &&
        frame.transfer_id == 0U &&
        !worker->transfer.staging_live &&
        !worker->transfer.wallpaper_open &&
        worker->active_radio_epoch != 0U &&
        worker->rebind_worker.active_session_epoch != 0U &&
        !worker->radio_stop_pending) {
        wallpaper_transfer_service_open(&worker->transfer);
        ESP_LOGW(
            "wallpaper_io",
            "EEBADGE_BLE_READY_REPAIR active_radio_epoch=%" PRIu64
            " transport_epoch=%" PRIu64,
            worker->active_radio_epoch,
            worker->rebind_worker.active_session_epoch);
    }
    if ((frame.opcode == WALLPAPER_OP_BEGIN ||
         frame.opcode == WALLPAPER_OP_COMMIT) &&
        !acquire_or_hold_transfer_owner(worker)) {
        publish_delete_busy(
            worker, event->wire_header_recognized,
            &event->wire_header);
        (void)refresh_storage_info(worker);
        return;
    }
    const wallpaper_transfer_peer_t peer = transfer_peer(event);
    if (frame.opcode == WALLPAPER_OP_BEGIN) {
        reset_transfer_window_diagnostics(worker);
        const wallpaper_transfer_result_t result =
            wallpaper_transfer_service_begin(
                &worker->transfer, peer, frame.transfer_id,
                &frame.body.begin, now_seconds());
        publish_transfer_result(worker, &result);
        release_transfer_owner_if_no_staging(worker);
        (void)refresh_storage_info(worker);
    } else if (frame.opcode == WALLPAPER_OP_QUERY) {
        reset_transfer_window_diagnostics(worker);
        const wallpaper_transfer_result_t result =
            wallpaper_transfer_service_query(
                &worker->transfer, peer, frame.transfer_id,
                frame.version, now_seconds());
        publish_transfer_result(worker, &result);
        release_transfer_owner_if_no_staging(worker);
        (void)refresh_storage_info(worker);
    } else if (frame.opcode == WALLPAPER_OP_COMMIT) {
        reset_transfer_window_diagnostics(worker);
        (void)wallpaper_io_handle_commit_event(
            &worker->transfer, peer, frame.transfer_id,
            frame.version, now_seconds(),
            &worker->catalog_invalidation,
            commit_event_publish_wire,
            commit_event_publish_transfer,
            emit_catalog_invalidation_result,
            commit_event_finalize, commit_event_refresh, worker);
    } else if (frame.opcode == WALLPAPER_OP_ABORT) {
        reset_transfer_window_diagnostics(worker);
        const wallpaper_status_frame_t status =
            wallpaper_transfer_service_abort(
                &worker->transfer, peer, frame.transfer_id,
                frame.version, now_seconds());
        (void)publish_wire_status(worker, &status);
        publish_transfer_state(worker, &status);
        release_transfer_owner_if_no_staging(worker);
        (void)refresh_storage_info(worker);
    }
}

static void handle_data_frame(
    wallpaper_io_worker_t *worker,
    const wallpaper_ble_event_t *event)
{
    wallpaper_data_frame_t frame;
    const wallpaper_protocol_result_t decode =
        wallpaper_protocol_decode_data(
            event->frame, event->frame_length, &frame);
    if (decode != WALLPAPER_PROTOCOL_OK) {
        const wallpaper_status_frame_t status =
            wallpaper_io_decoder_error_status(
                &worker->transfer, event->wire_header_recognized,
                &event->wire_header, decode,
                repository_count(worker), repository_capacity(worker));
        (void)publish_wire_status(worker, &status);
        publish_transfer_state(worker, &status);
        return;
    }
    if (!acquire_or_hold_transfer_owner(worker)) {
        publish_delete_busy(
            worker, event->wire_header_recognized,
            &event->wire_header);
        return;
    }
    const UBaseType_t queued =
        uxQueueMessagesWaiting(worker->transport.event_queue);
    if (queued > worker->transfer_window_queue_watermark) {
        worker->transfer_window_queue_watermark = queued;
    }
    const uint32_t offset_before = worker->transfer.next_offset;
    const bool staging_before = worker->transfer.staging_live;
    const wallpaper_transfer_result_t result =
        wallpaper_transfer_service_data(
            &worker->transfer, transfer_peer(event),
            &frame, now_seconds());
    if (worker->transfer.next_offset > offset_before) {
        if (worker->transfer_window_frames == 0U) {
            worker->transfer_window_first_offset = frame.offset;
            worker->transfer_window_flash_start_us =
                worker->last_append_start_us;
        }
        ++worker->transfer_window_frames;
        worker->transfer_window_flash_end_us =
            worker->last_append_end_us;
    }
    if (result.status_ready) {
        publish_transfer_result(worker, &result);
        const int64_t progress_sent_us = esp_timer_get_time();
        if (result.status.opcode == WALLPAPER_OP_PROGRESS &&
            result.status.error_code == WALLPAPER_ERROR_NONE &&
            worker->transfer_window_frames != 0U) {
            const int64_t append_us =
                worker->transfer_window_flash_end_us >=
                        worker->transfer_window_flash_start_us
                    ? worker->transfer_window_flash_end_us -
                          worker->transfer_window_flash_start_us
                    : 0;
            ESP_LOGI(
                "wallpaper_io",
                "EEBADGE_BLE_WINDOW transfer_id=%" PRIu32
                " first_offset=%" PRIu32 " last_offset=%" PRIu32
                " frames=%u flash_start_us=%" PRId64
                " flash_end_us=%" PRId64 " append_window_us=%" PRId64
                " progress_sent_us=%" PRId64 " queue_watermark=%u",
                result.status.transfer_id,
                worker->transfer_window_first_offset,
                result.status.next_offset,
                (unsigned)worker->transfer_window_frames,
                worker->transfer_window_flash_start_us,
                worker->transfer_window_flash_end_us,
                append_us, progress_sent_us,
                (unsigned)worker->transfer_window_queue_watermark);
            reset_transfer_window_diagnostics(worker);
        } else if (result.status.error_code != WALLPAPER_ERROR_NONE) {
            reset_transfer_window_diagnostics(worker);
        }
    }
    release_transfer_owner_if_no_staging(worker);
    if (staging_before != worker->transfer.staging_live ||
        worker->transfer.cleanup_pending) {
        (void)refresh_storage_info(worker);
    }
}

static wallpaper_rebind_candidate_t rebind_candidate_from_transport_event(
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

static bool handle_rebind_transport_event(
    wallpaper_io_worker_t *worker,
    const wallpaper_ble_event_t *event)
{
    wallpaper_io_rebind_event_t rebind_event = {
        .candidate = rebind_candidate_from_transport_event(event),
        .security = event->security,
        .occurred_at_ms = event->event_time_ms,
        .occurred_at_valid =
            event->type == WALLPAPER_BLE_EVENT_DISCONNECTED,
    };
    if (event->type == WALLPAPER_BLE_EVENT_CONNECTED) {
        rebind_event.type = WALLPAPER_IO_REBIND_EVENT_CONNECTED;
    } else if (event->type == WALLPAPER_BLE_EVENT_IDENTITY_RESOLVED) {
        rebind_event.type = WALLPAPER_IO_REBIND_EVENT_IDENTITY_RESOLVED;
    } else if (event->type == WALLPAPER_BLE_EVENT_SECURED) {
        rebind_event.type = WALLPAPER_IO_REBIND_EVENT_SECURED;
    } else if (event->type == WALLPAPER_BLE_EVENT_DISCONNECTED) {
        rebind_event.type = WALLPAPER_IO_REBIND_EVENT_DISCONNECTED;
    } else if (event->type == WALLPAPER_BLE_EVENT_PASSKEY_DISPLAYED) {
        rebind_event.type = WALLPAPER_IO_REBIND_EVENT_PASSKEY_DISPLAYED;
    } else if (event->type == WALLPAPER_BLE_EVENT_REBIND_FRAME) {
        rebind_event.type = WALLPAPER_IO_REBIND_EVENT_FRAME;
        rebind_event.frame_error = wallpaper_rebind_decode_request(
            event->frame, event->frame_length, &rebind_event.request);
        if (event->frame_length == WALLPAPER_REBIND_REQUEST_BYTES) {
            memcpy(
                rebind_event.malformed_nonce, &event->frame[8],
                sizeof(rebind_event.malformed_nonce));
        }
        rebind_event.admission_busy =
            worker->transfer.staging_live ||
            worker->transfer.cleanup_pending;
    } else if (event->type == WALLPAPER_BLE_EVENT_BUSY) {
        rebind_event.type = WALLPAPER_IO_REBIND_EVENT_BUSY;
        if (worker->rebind_worker.connected) {
            rebind_event.candidate =
                worker->rebind_worker.connected_candidate;
        }
    } else {
        return false;
    }
    wallpaper_io_rebind_worker_handle_event(
        &worker->rebind_worker, &rebind_event, true,
        now_milliseconds());
    return true;
}

static void auth_loss_publish_aborted(
    void *ctx, const wallpaper_status_frame_t *status)
{
    wallpaper_io_worker_t *worker = ctx;
    (void)publish_wire_status(worker, status);
    publish_transfer_state(worker, status);
}

static void auth_loss_release_transfer_owner(void *ctx)
{
    release_transfer_owner_if_no_staging(ctx);
}

static void auth_loss_refresh_storage_info(void *ctx)
{
    (void)refresh_storage_info(ctx);
}

static void handle_authentication_failed(
    wallpaper_io_worker_t *worker,
    const wallpaper_ble_event_t *event)
{
    const wallpaper_io_auth_loss_port_t port = {
        .transfer = &worker->transfer,
        .publish_aborted = auth_loss_publish_aborted,
        .release_transfer_owner = auth_loss_release_transfer_owner,
        .refresh_storage_info = auth_loss_refresh_storage_info,
        .ctx = worker,
    };
    const bool auth_loss_cleanup_required =
        worker->transfer.staging_live;
    const bool auth_loss_cleanup_succeeded =
        wallpaper_io_auth_loss_apply(
            &port, event->peer.bytes, event->peer.length);
    const bool auth_loss_cleanup_safe =
        !auth_loss_cleanup_required ||
        auth_loss_cleanup_succeeded;
    const wallpaper_rebind_candidate_t candidate =
        rebind_candidate_from_transport_event(event);
    const bool exact_same_identity_transaction_active =
        worker->rebind.session.active &&
        worker->rebind.same_identity &&
        wallpaper_io_rebind_candidate_equal(
            &worker->rebind.transaction_candidate,
            &candidate);
    const bool exact_same_owner_rebind_allowed =
        auth_loss_cleanup_safe &&
        wallpaper_owner_store_matches(
            &worker->owner_store, event->peer) &&
        worker->rebind_worker.connected &&
        wallpaper_io_rebind_candidate_equal(
            &worker->rebind_worker.connected_candidate,
            &candidate) &&
        (wallpaper_ble_transport_rebind_request_pending(
             &worker->transport, &candidate) ||
         exact_same_identity_transaction_active);
    if (exact_same_owner_rebind_allowed) {
        /*
         * The terminal latch preempts the FIFO, so retain this one exact
         * subscribed suffix-07 request long enough to establish the
         * journaled repeat-pairing transaction.  Revoking authorization
         * keeps all legacy GATT traffic closed while the request runs.
         */
        (void)wallpaper_ble_transport_authorize_connection(
            &worker->transport, candidate.connection_handle,
            candidate.connection_incarnation, candidate.peer, false);
        worker->rebind_worker.connected_owner = false;
        return;
    }
    if (!wallpaper_ble_transport_revoke_authorized_event(
            &worker->transport, event)) {
        wallpaper_io_rebind_request_disconnect(
            &worker->rebind_worker, &candidate);
    }
}

static void handle_transport_event(
    wallpaper_io_worker_t *worker,
    const wallpaper_ble_event_t *event)
{
    if (event->session_epoch !=
            worker->rebind_worker.active_session_epoch ||
        event->transport_generation !=
            wallpaper_ble_transport_generation(
                &worker->transport) ||
        (event->type != WALLPAPER_BLE_EVENT_BUSY &&
         event->type != WALLPAPER_BLE_EVENT_DISCONNECTED &&
         event->type !=
             WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED &&
         !wallpaper_ble_transport_event_is_current(
              &worker->transport, event))) {
        return;
    }
    if ((event->type == WALLPAPER_BLE_EVENT_CONTROL_FRAME ||
         event->type == WALLPAPER_BLE_EVENT_DATA_FRAME) &&
        !wallpaper_ble_transport_event_is_authorized(
            &worker->transport, event)) {
        return;
    }
    if (event->type == WALLPAPER_BLE_EVENT_SECURED) {
        const wallpaper_rebind_candidate_t candidate =
            rebind_candidate_from_transport_event(event);
        if (!wallpaper_ble_transport_candidate_is_current(
                &worker->transport, &candidate)) {
            return;
        }
    }
    if (event->type ==
            WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED) {
        handle_authentication_failed(worker, event);
        return;
    }
    const bool unowned_busy =
        event->type == WALLPAPER_BLE_EVENT_BUSY &&
        worker->rebind_worker.connected &&
        !worker->rebind_worker.connected_owner;
    if (handle_rebind_transport_event(worker, event)) {
        if (event->type == WALLPAPER_BLE_EVENT_DISCONNECTED) {
            wallpaper_transfer_service_disconnect(
                &worker->transfer, transfer_peer(event), now_seconds());
            release_transfer_owner_if_no_staging(worker);
            (void)refresh_storage_info(worker);
        }
        if (event->type != WALLPAPER_BLE_EVENT_BUSY || unowned_busy) {
            return;
        }
    }
    if (event->type == WALLPAPER_BLE_EVENT_CONTROL_FRAME) {
        handle_control_frame(worker, event);
    } else if (event->type == WALLPAPER_BLE_EVENT_DATA_FRAME) {
        handle_data_frame(worker, event);
    } else if (event->type == WALLPAPER_BLE_EVENT_BUSY) {
        const wallpaper_status_frame_t status =
            wallpaper_io_local_error_status(
                &worker->transfer, false, NULL,
                WALLPAPER_ERROR_BUSY, repository_count(worker),
                repository_capacity(worker));
        (void)publish_wire_status(worker, &status);
        publish_transfer_state(worker, &status);
    }
}

static void copy_entry(
    app_ui_wallpaper_item_t *item,
    const wallpaper_entry_t *entry)
{
    memset(item, 0, sizeof(*item));
    if (entry == NULL) {
        return;
    }
    item->item_id = entry->item_id;
    item->kind = entry->built_in
                     ? APP_UI_WALLPAPER_ITEM_BUILT_IN
                     : APP_UI_WALLPAPER_ITEM_CUSTOM;
    item->available = entry->available ? 1U : 0U;
    item->media_kind = entry->media.kind;
    item->package_version = entry->media.package_version;
    item->frame_count = entry->media.frame_count;
    item->duration_ticks = entry->media.duration_ticks;
    item->byte_length = entry->byte_length;
    (void)snprintf(item->name, sizeof(item->name), "%s", entry->title);
    (void)snprintf(
        item->blob_key, sizeof(item->blob_key), "%s", entry->blob_key);
}

static bool animation_item_is_available(
    const wallpaper_io_worker_t *worker, uint32_t item_id)
{
    const size_t total =
        wallpaper_repository_catalog_count(&worker->repository);
    for (size_t index = 0U; index < total; ++index) {
        const wallpaper_entry_t *entry =
            wallpaper_repository_catalog_at(&worker->repository, index);
        if (entry != NULL && entry->item_id == item_id) {
            return entry->media.kind == WALLPAPER_MEDIA_ANIMATION;
        }
    }
    return false;
}

static bool animation_item_is_available_for_gate(
    void *ctx, uint32_t item_id)
{
    return animation_item_is_available(ctx, item_id);
}

static bool publish_playback_gate(
    wallpaper_io_worker_t *worker,
    const task_wallpaper_worker_command_t *command, bool allowed)
{
    task_wallpaper_worker_result_t result = {
        .type = TASK_WALLPAPER_RESULT_PLAYBACK_GATE,
        .payload.playback_gate = {
            .item_id = command->item_id,
            .request_sequence = command->request_sequence,
            .allowed = allowed,
        },
    };
    return publish_catalog_result(worker, &result);
}

static bool projection_slot_at(
    void *context, uint16_t visible_index,
    app_ui_wallpaper_slot_t *slot)
{
    wallpaper_io_worker_t *worker = context;
    if (worker == NULL || slot == NULL) {
        return false;
    }
    memset(slot, 0, sizeof(*slot));
    const wallpaper_entry_t *entry =
        wallpaper_repository_catalog_at(
            &worker->repository, visible_index);
    if (entry == NULL) {
        return false;
    }
    slot->visible_index = visible_index;
    slot->valid = 1U;
    copy_entry(&slot->item, entry);
    return true;
}

static bool publish_carousel(
    wallpaper_io_worker_t *worker,
    const task_wallpaper_worker_command_t *command)
{
    const size_t total =
        wallpaper_repository_catalog_count(&worker->repository);
    if (total > UINT16_MAX) {
        return false;
    }
    const wallpaper_projection_catalog_view_t view = {
        .catalog_revision = wallpaper_repository_catalog_revision(
            &worker->repository),
        .total_count = (uint16_t)total,
        .custom_capacity = worker->repository_config.custom_capacity,
        .context = worker,
        .slot_at = projection_slot_at,
    };
    task_wallpaper_worker_result_t result;
    if (!wallpaper_io_worker_projection_build_result(
            &view, command, &result)) {
        return false;
    }
    return task_wallpaper_enqueue_worker_result(
        worker->business, &result);
}

static bool publish_idle_status_for_rebind_start(void *ctx)
{
    return publish_idle_status(ctx, false);
}

static bool handle_worker_command(
    wallpaper_io_worker_t *worker,
    const task_wallpaper_worker_command_t *command)
{
    if (command->type == TASK_WALLPAPER_WORKER_RADIO_START) {
        if (!task_wallpaper_radio_epoch_is_current(
                worker->business, command->radio_epoch)) {
            return false;
        }
        const bool upload_storage_ready =
            upload_storage_ready_for_advertising(worker);
        if (!wallpaper_io_storage_gate_allows(
                WALLPAPER_IO_STORAGE_SCOPE_UPLOAD,
                upload_storage_ready) ||
            !task_wallpaper_radio_epoch_is_current(
                worker->business, command->radio_epoch)) {
            ESP_LOGE(
                "wallpaper_io",
                "EEBADGE_WALLPAPER_ADVERTISING_STORAGE_NOT_READY "
                "radio_epoch=%" PRIu64,
                command->radio_epoch);
            return false;
        }
        radio_start_context_t start_context = {
            .worker = worker,
            .command = command,
        };
        const bool started = wallpaper_io_rebind_handle_radio_start(
            &worker->rebind_worker, &worker->transfer,
            &worker->active_radio_epoch,
            command->radio_epoch, radio_start_is_current,
            rebind_radio_start_before_advertising, &start_context,
            publish_idle_status_for_rebind_start, worker);
        if (!started && worker->rebind_worker.teardown_requested) {
            const bool compensation_complete =
                wallpaper_io_rebind_worker_teardown_complete(
                    &worker->rebind_worker);
            worker->radio_stop_pending = !compensation_complete;
            worker->radio_start_compensation_pending =
                !compensation_complete;
            if (compensation_complete) {
                worker->rebind_worker.active_session_epoch = 0U;
            }
        }
        return false;
    }
    if (command->type == TASK_WALLPAPER_WORKER_LOAD_CAROUSEL) {
        worker->active_catalog_epoch = command->catalog_epoch;
        (void)publish_carousel(worker, command);
        (void)publish_catalog_invalidation(worker);
        return false;
    }
    if (command->type == TASK_WALLPAPER_WORKER_DELETE_ITEM) {
        if (!task_wallpaper_catalog_epoch_is_current(
                worker->business, command->catalog_epoch)) {
            return false;
        }
        if (task_wallpaper_io_owner(worker->business) !=
                TASK_WALLPAPER_IO_OWNER_DELETE ||
            worker->transfer.staging_live) {
            task_wallpaper_worker_result_t active_transfer = {
                .type = TASK_WALLPAPER_RESULT_DELETE_ITEM,
                .payload.delete_item = {
                    .item_id = command->item_id,
                    .result = map_delete_result(
                        WALLPAPER_REPOSITORY_DELETE_STORAGE_IO),
                },
            };
            worker->active_catalog_epoch = command->catalog_epoch;
            if (!publish_catalog_result(
                    worker, &active_transfer)) {
                ESP_LOGD(
                    "wallpaper_io",
                    "Delete rejection dropped after session close");
            }
            return false;
        }
        const wallpaper_repository_delete_result_t delete_result =
            wallpaper_repository_delete(
                &worker->repository, command->item_id);
        const task_wallpaper_delete_result_code_t delete_result_code =
            map_delete_result(delete_result);
        if (delete_result == WALLPAPER_REPOSITORY_DELETE_OK) {
            const bool repository_count_synced =
                wallpaper_transfer_service_set_repository_count(
                    &worker->transfer, repository_count(worker));
            if (!repository_count_synced) {
                ESP_LOGE(
                    "wallpaper_io",
                    "Post-delete repository count invariant failed");
            }
            (void)refresh_storage_info(worker);
        }
        task_wallpaper_worker_result_t result = {
            .type = TASK_WALLPAPER_RESULT_DELETE_ITEM,
            .payload.delete_item = {
                .item_id = command->item_id,
                .result = delete_result_code,
            },
        };
        worker->active_catalog_epoch = command->catalog_epoch;
        const bool delete_result_published =
            publish_catalog_result(worker, &result);
        (void)delete_result_published;
        return false;
    }
    if (command->type == TASK_WALLPAPER_WORKER_PLAYBACK_START) {
        if (!task_wallpaper_catalog_epoch_is_current(
                worker->business, command->catalog_epoch)) {
            return false;
        }
        worker->active_catalog_epoch = command->catalog_epoch;
        wallpaper_io_playback_gate_t gate;
        if (!wallpaper_io_playback_start(
                &worker->transfer, animation_item_is_available_for_gate,
                worker, command->item_id, command->request_sequence,
                &gate)) {
            return false;
        }
        const bool delivered = publish_playback_gate(
            worker, command, gate.allowed);
        wallpaper_io_playback_gate_delivery_complete(
            &worker->transfer, &gate, delivered);
        return false;
    }
    if (command->type == TASK_WALLPAPER_WORKER_PLAYBACK_STOP) {
        wallpaper_io_playback_stop(&worker->transfer);
        return false;
    }
    if (command->type == TASK_WALLPAPER_WORKER_REBIND_CANCEL) {
        wallpaper_io_rebind_worker_cancel_active(
            &worker->rebind_worker);
        return false;
    }
    if (command->type == TASK_WALLPAPER_WORKER_CANCEL_TRANSFER) {
        wallpaper_io_playback_close(&worker->transfer);
        (void)wallpaper_transfer_service_close(&worker->transfer);
        release_transfer_owner_if_no_staging(worker);
        return true;
    }
    if (command->type == TASK_WALLPAPER_WORKER_RADIO_STOP) {
        wallpaper_io_playback_radio_stop(&worker->transfer);
        close_transfer_and_release(worker);
        const bool complete = wallpaper_io_rebind_worker_radio_stop(
            &worker->rebind_worker);
        const bool transfer_complete =
            !worker->transfer.staging_live;
        worker->radio_stop_pending =
            !complete || !transfer_complete;
        worker->radio_start_compensation_pending = false;
        if (complete && transfer_complete) {
            worker->active_radio_epoch = 0U;
            worker->rebind_worker.active_session_epoch = 0U;
        }
        return complete && transfer_complete;
    }
    return false;
}

static bool perform_factory_reset(wallpaper_io_worker_t *worker)
{
    task_wallpaper_io_owner_t previous_owner =
        TASK_WALLPAPER_IO_OWNER_IDLE;
    if (!task_wallpaper_try_acquire_closed_lifecycle(
            worker->business, &previous_owner)) {
        return false;
    }

    wallpaper_io_playback_teardown(&worker->transfer);
    (void)wallpaper_transfer_service_close(&worker->transfer);
    worker->active_radio_epoch = 0U;
    worker->rebind_worker.active_session_epoch = 0U;
    bool reset_succeeded =
        wallpaper_io_rebind_worker_factory_reset(
            &worker->rebind_worker);
    if (reset_succeeded) {
        reset_succeeded = wallpaper_ble_transport_factory_reset(
            &worker->transport);
    }
    bool repository_reset = false;
    if (reset_succeeded) {
        repository_reset = wallpaper_repository_factory_reset(
            &worker->repository);
        reset_succeeded = repository_reset;
    }
    if (repository_reset) {
        wallpaper_io_catalog_invalidation_latch(
            &worker->catalog_invalidation,
            WALLPAPER_IO_CATALOG_INVALIDATED_FACTORY_RESET,
            wallpaper_repository_catalog_revision(
                &worker->repository));
    }
    if (reset_succeeded) {
        reset_succeeded =
            wallpaper_io_rebind_worker_reconcile_boot(
                &worker->rebind_worker);
    }
    if (reset_succeeded) {
        const wallpaper_status_frame_t status =
            wallpaper_transfer_service_factory_reset(
                &worker->transfer, repository_count(worker),
                repository_capacity(worker));
        (void)publish_idle_status(worker, false);
        (void)refresh_storage_info(worker);
        reset_succeeded =
            status.error_code == WALLPAPER_ERROR_NONE;
    }
    (void)task_wallpaper_release_lifecycle(worker->business);
    (void)publish_catalog_invalidation(worker);
    return reset_succeeded;
}

static void close_worker_nvs(wallpaper_io_worker_t *worker)
{
    if (worker->legacy_nvs_open) {
        eebadge_nvs_close(&worker->legacy_nvs);
        worker->legacy_nvs_open = false;
    }
    if (worker->repository_nvs_open) {
        eebadge_nvs_close(&worker->repository_nvs);
        worker->repository_nvs_open = false;
    }
    if (worker->auth_nvs_open) {
        eebadge_nvs_close(&worker->auth_nvs);
        worker->auth_nvs_open = false;
    }
}

static bool migrate_legacy_wallpaper_nvs(wallpaper_io_worker_t *worker)
{
    if (!eebadge_nvs_open(
            &worker->legacy_nvs,
            WALLPAPER_IO_LEGACY_NVS_NAMESPACE)) {
        return false;
    }
    worker->legacy_nvs_open = true;
    const eebadge_kv_store_t legacy =
        eebadge_nvs_kv_store(&worker->legacy_nvs);
    const eebadge_kv_migration_key_t keys[] = {
        {.key = "wp_manifest_0",
         .destination = &worker->repository_kv},
        {.key = "wp_manifest_1",
         .destination = &worker->repository_kv},
        {.key = "wp_bi_hidden",
         .destination = &worker->repository_kv},
        {.key = WALLPAPER_OWNER_STORE_KEY,
         .destination = &worker->auth_kv},
    };
    const bool migrated = eebadge_kv_migrate(
        &legacy, keys, sizeof(keys) / sizeof(keys[0]),
        worker->legacy_migration_value,
        worker->legacy_migration_readback,
        sizeof(worker->legacy_migration_value));
    eebadge_nvs_close(&worker->legacy_nvs);
    worker->legacy_nvs_open = false;
    return migrated;
}

static esp_err_t initialize_worker_io(wallpaper_io_worker_t *worker)
{
    if (!worker->persistence_available) {
        ESP_LOGE("wallpaper_io", "persistence unavailable; refusing unowned state");
        return ESP_ERR_INVALID_STATE;
    }
    if (!eebadge_spiffs_mount(
            &worker->spiffs, WALLPAPER_IO_BLOB_PATH,
            WALLPAPER_IO_BLOB_PARTITION)) {
        return ESP_FAIL;
    }
    worker->spiffs_mounted = true;
    if (!eebadge_nvs_open(
            &worker->repository_nvs,
            WALLPAPER_IO_REPOSITORY_NVS_NAMESPACE)) {
        return ESP_FAIL;
    }
    worker->repository_nvs_open = true;
    if (!eebadge_nvs_open(
            &worker->auth_nvs,
            WALLPAPER_IO_AUTH_NVS_NAMESPACE)) {
        return ESP_FAIL;
    }
    worker->auth_nvs_open = true;
    worker->blobs = eebadge_spiffs_blob_store(&worker->spiffs);
    worker->repository_kv =
        eebadge_nvs_kv_store(&worker->repository_nvs);
    worker->auth_kv = eebadge_nvs_kv_store(&worker->auth_nvs);
    if (!migrate_legacy_wallpaper_nvs(worker)) {
        ESP_LOGE("wallpaper_io", "legacy NVS migration failed; security closed");
        return ESP_FAIL;
    }
    wallpaper_repository_default_config(&worker->repository_config);
    worker->repository_config.blob_directory =
        WALLPAPER_IO_BLOB_PATH;
    if (!wallpaper_owner_store_open(
            &worker->owner_store, &worker->auth_kv) ||
        !wallpaper_repository_open(
            &worker->repository, &worker->blobs,
            &worker->repository_kv, &worker->repository_config)) {
        return ESP_FAIL;
    }
    const wallpaper_transfer_storage_port_t port =
        storage_port(worker);
    const wallpaper_transfer_config_t transfer_config = {
        .logical_window = WALLPAPER_IO_LOGICAL_WINDOW,
        .repository_count = repository_count(worker),
        .repository_capacity = repository_capacity(worker),
        .media_validator = {
            .validate_media = validate_media,
            .ctx = worker,
        },
    };
    if (!wallpaper_transfer_service_init(
            &worker->transfer, &port, &transfer_config)) {
        return ESP_FAIL;
    }
    const esp_err_t transport_error =
        wallpaper_ble_transport_init(&worker->transport);
    worker->transport_initialized = worker->transport.initialized;
    if (transport_error != ESP_OK) {
        return transport_error;
    }
    worker->transport_initialized = true;
    const wallpaper_rebind_ports_t service_ports =
        rebind_service_ports(worker);
    if (!wallpaper_rebind_service_init(
            &worker->rebind, &worker->owner_store,
            &worker->auth_kv, &service_ports)) {
        return ESP_FAIL;
    }
    const wallpaper_io_rebind_worker_ports_t io_ports =
        rebind_worker_ports(worker);
    if (!wallpaper_io_rebind_worker_init(
            &worker->rebind_worker, &worker->rebind,
            &worker->owner_store, &io_ports)) {
        return ESP_FAIL;
    }
    (void)wallpaper_io_rebind_worker_reconcile_boot(
        &worker->rebind_worker);
    ESP_LOGI(
        "wallpaper_io",
        "EEBADGE_WALLPAPER_IO_MEMORY internal_free=%u dma_largest=%u",
        (unsigned)heap_caps_get_free_size(
            MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
        (unsigned)heap_caps_get_largest_free_block(
            MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
    (void)refresh_storage_info(worker);
    (void)publish_idle_status(worker, false);
    return ESP_OK;
}

static void worker_task(void *arg)
{
    wallpaper_io_worker_t *worker = arg;
    atomic_store_explicit(
        &s_worker_task_identity,
        (uintptr_t)xTaskGetCurrentTaskHandle(),
        memory_order_release);
    worker->initialization_error = initialize_worker_io(worker);
    (void)xSemaphoreGive(worker->initialization_done);
    if (worker->initialization_error != ESP_OK) {
        atomic_store_explicit(
            &s_worker_task_identity, 0U, memory_order_release);
        wallpaper_io_shutdown_guard_mark_worker_exited(
            &worker->shutdown_guard);
        (void)xSemaphoreGive(worker->worker_exited);
        vTaskDelete(NULL);
        return;
    }
    for (;;) {
        /* Raw rejected CONNECT cleanup is generation-independent and must
         * continue even after the owning Wallpaper epoch reached zero. */
        const bool transport_idle =
            wallpaper_ble_transport_poll(&worker->transport);
        if (wallpaper_io_shutdown_guard_stop_requested(
                &worker->shutdown_guard)) {
            if (!worker->shutdown_teardown_started) {
                wallpaper_io_playback_teardown(&worker->transfer);
                close_transfer_and_release(worker);
                (void)wallpaper_io_rebind_worker_radio_stop(
                    &worker->rebind_worker);
                worker->radio_start_compensation_pending = false;
                worker->shutdown_teardown_started = true;
            }
            if (wallpaper_io_worker_shutdown_can_exit(
                    wallpaper_io_rebind_worker_teardown_complete(
                        &worker->rebind_worker),
                    worker->transfer.staging_live,
                    transport_idle)) {
                break;
            }
            const uint64_t transport_epoch =
                worker->rebind_worker.active_session_epoch;
            if (transport_epoch != 0U) {
                wallpaper_ble_event_t event;
                if (wallpaper_ble_transport_take_event(
                        &worker->transport,
                        transport_epoch, &event)) {
                    handle_transport_event(worker, &event);
                }
                wallpaper_io_rebind_worker_poll(
                    &worker->rebind_worker, now_milliseconds());
            }
            poll_transfer_cleanup(worker);
            (void)ulTaskNotifyTake(
                pdTRUE, pdMS_TO_TICKS(
                            WALLPAPER_IO_WORKER_COMMAND_POLL_MS));
            continue;
        }
        (void)publish_catalog_invalidation(worker);
        uint8_t reset_request;
        if (xQueueReceive(
                worker->reset_queue, &reset_request, 0) == pdTRUE) {
            (void)reset_request;
            if (wallpaper_io_reset_guard_worker_begin(
                    &worker->reset_guard)) {
                const bool result = perform_factory_reset(worker);
                if (wallpaper_io_reset_guard_worker_complete(
                        &worker->reset_guard, result)) {
                    (void)xSemaphoreGive(worker->reset_done);
                }
            }
            continue;
        }
        bool teardown = false;
        task_wallpaper_worker_command_t command;
        if (!worker->radio_stop_pending &&
            task_wallpaper_take_worker_command(
                worker->business, &command)) {
            /* At most one command action is allowed in flight. */
            if (!wallpaper_io_shutdown_guard_stop_requested(
                    &worker->shutdown_guard)) {
                teardown = handle_worker_command(worker, &command);
            }
        }
        if (!teardown &&
            !wallpaper_io_shutdown_guard_stop_requested(
                &worker->shutdown_guard) &&
            worker->rebind_worker.active_session_epoch != 0U) {
            const uint64_t transport_epoch =
                worker->rebind_worker.active_session_epoch;
            wallpaper_ble_event_t event;
            if (wallpaper_ble_transport_take_event(
                    &worker->transport,
                    transport_epoch, &event)) {
                handle_transport_event(worker, &event);
            }
            wallpaper_io_rebind_worker_poll(
                &worker->rebind_worker, now_milliseconds());
            if (worker->radio_stop_pending &&
                wallpaper_io_rebind_worker_teardown_complete(
                    &worker->rebind_worker) &&
                !worker->transfer.staging_live) {
                const bool start_compensation =
                    worker->radio_start_compensation_pending;
                worker->radio_stop_pending = false;
                worker->radio_start_compensation_pending = false;
                if (!start_compensation) {
                    worker->active_radio_epoch = 0U;
                }
                worker->rebind_worker.active_session_epoch = 0U;
                teardown = !start_compensation;
            }
            poll_transfer_cleanup(worker);
        }
        (void)ulTaskNotifyTake(
            pdTRUE, pdMS_TO_TICKS(
                        WALLPAPER_IO_WORKER_COMMAND_POLL_MS));
    }
    wallpaper_io_playback_teardown(&worker->transfer);
    close_transfer_and_release(worker);
    worker->active_catalog_epoch = 0U;
    worker->active_radio_epoch = 0U;
    worker->rebind_worker.active_session_epoch = 0U;
    atomic_store_explicit(
        &s_worker_task_identity, 0U, memory_order_release);
    wallpaper_io_shutdown_guard_mark_worker_exited(
        &worker->shutdown_guard);
    (void)xSemaphoreGive(worker->worker_exited);
    vTaskDelete(NULL);
}

static int deinit_worker_transport(void *ctx)
{
    return (int)wallpaper_ble_transport_deinit(
        (wallpaper_ble_transport_t *)ctx);
}

static esp_err_t cleanup_start_failure(wallpaper_io_worker_t *worker)
{
    wallpaper_io_playback_teardown(&worker->transfer);
    close_transfer_and_release(worker);
    if (worker->transport_initialized) {
        const int transport_error =
            wallpaper_io_transport_cleanup_retry(
                &worker->transport_initialized,
                deinit_worker_transport, &worker->transport);
        if (transport_error != ESP_OK) {
            worker->start_cleanup_pending = true;
            return (esp_err_t)transport_error;
        }
    }
    if (worker->worker_exited != NULL) {
        vSemaphoreDelete(worker->worker_exited);
    }
    if (worker->reset_done != NULL) {
        vSemaphoreDelete(worker->reset_done);
    }
    if (worker->initialization_done != NULL) {
        vSemaphoreDelete(worker->initialization_done);
    }
    if (worker->reset_lock != NULL) {
        vSemaphoreDelete(worker->reset_lock);
    }
    if (worker->reset_queue != NULL) {
        vQueueDelete(worker->reset_queue);
    }
    close_worker_nvs(worker);
    (void)eebadge_directory_blob_stream_close(
        &worker->upload_stream);
    if (worker->spiffs_mounted) {
        (void)eebadge_spiffs_unmount(&worker->spiffs);
        worker->spiffs_mounted = false;
    }
    memset(worker, 0, sizeof(*worker));
    return ESP_OK;
}

static esp_err_t wallpaper_io_worker_start_locked(
    task_wallpaper_t *business, bool persistence_available)
{
    wallpaper_io_worker_t *worker = &s_worker;
    if (business == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (worker->start_cleanup_pending) {
        if (worker->business != business) {
            return ESP_ERR_INVALID_STATE;
        }
        const esp_err_t cleanup_error =
            cleanup_start_failure(worker);
        if (cleanup_error != ESP_OK) {
            return cleanup_error;
        }
    }
    if (worker->started) {
        return worker->business == business &&
                       worker->persistence_available ==
                           persistence_available &&
                       !wallpaper_io_shutdown_guard_stop_requested(
                           &worker->shutdown_guard)
                   ? ESP_OK : ESP_ERR_INVALID_STATE;
    }
    const task_wallpaper_io_owner_t owner =
        task_wallpaper_io_owner(business);
    if (owner != TASK_WALLPAPER_IO_OWNER_IDLE &&
        owner != TASK_WALLPAPER_IO_OWNER_LIFECYCLE) {
        return ESP_ERR_INVALID_STATE;
    }
    const bool release_stopped_lifecycle =
        owner == TASK_WALLPAPER_IO_OWNER_LIFECYCLE;
    memset(worker, 0, sizeof(*worker));
    worker->business = business;
    worker->persistence_available = persistence_available;
    wallpaper_io_reset_guard_init(&worker->reset_guard);
    wallpaper_io_shutdown_guard_init(&worker->shutdown_guard);
    worker->reset_queue = xQueueCreate(
        WALLPAPER_IO_RESET_QUEUE_DEPTH, sizeof(uint8_t));
    worker->reset_lock = xSemaphoreCreateMutex();
    worker->reset_done = xSemaphoreCreateBinary();
    worker->initialization_done = xSemaphoreCreateBinary();
    worker->worker_exited = xSemaphoreCreateBinary();
    if (worker->reset_queue == NULL ||
        worker->reset_lock == NULL ||
        worker->reset_done == NULL ||
        worker->initialization_done == NULL ||
        worker->worker_exited == NULL) {
        const esp_err_t cleanup_error =
            cleanup_start_failure(worker);
        return cleanup_error != ESP_OK
                   ? cleanup_error : ESP_ERR_NO_MEM;
    }
    if (xTaskCreate(
            worker_task, "wallpaper_io",
            WALLPAPER_IO_WORKER_STACK_BYTES, worker,
            WALLPAPER_IO_WORKER_PRIORITY,
            &worker->task_handle) != pdPASS) {
        const esp_err_t cleanup_error =
            cleanup_start_failure(worker);
        return cleanup_error != ESP_OK
                   ? cleanup_error : ESP_ERR_NO_MEM;
    }
    const BaseType_t initialization_wait = xSemaphoreTake(
        worker->initialization_done, portMAX_DELAY);
    if (initialization_wait != pdTRUE) {
        abort();
    }
    if (worker->initialization_error != ESP_OK) {
        const esp_err_t initialization_error =
            worker->initialization_error;
        const BaseType_t worker_exit_wait = xSemaphoreTake(
            worker->worker_exited, portMAX_DELAY);
        if (worker_exit_wait != pdTRUE) {
            abort();
        }
        const esp_err_t cleanup_error =
            cleanup_start_failure(worker);
        return cleanup_error != ESP_OK
                   ? cleanup_error : initialization_error;
    }
    worker->started = true;
    if (release_stopped_lifecycle) {
        (void)task_wallpaper_release_lifecycle(business);
    }
    return ESP_OK;
}

static esp_err_t wallpaper_io_worker_stop_locked(void)
{
    wallpaper_io_worker_t *worker = &s_worker;
    if (!worker->started) {
        return ESP_OK;
    }
    if (!wallpaper_io_shutdown_guard_stop_requested(
            &worker->shutdown_guard)) {
        task_wallpaper_io_owner_t previous_owner =
            TASK_WALLPAPER_IO_OWNER_IDLE;
        if (!task_wallpaper_try_acquire_closed_lifecycle(
                worker->business, &previous_owner)) {
            return ESP_ERR_INVALID_STATE;
        }
        if (!wallpaper_io_shutdown_guard_request_stop(
                &worker->shutdown_guard, false)) {
            (void)task_wallpaper_rollback_lifecycle(
                worker->business, previous_owner);
            return ESP_ERR_INVALID_STATE;
        }
    }
    if (!worker->worker_exit_observed) {
        const TickType_t timeout =
            pdMS_TO_TICKS(WALLPAPER_IO_STOP_TIMEOUT_MS);
        if (xSemaphoreTake(worker->worker_exited, timeout) != pdTRUE) {
            return ESP_ERR_TIMEOUT;
        }
        worker->worker_exit_observed = true;
    }
    if (!wallpaper_io_shutdown_guard_worker_exited(
            &worker->shutdown_guard)) {
        return ESP_ERR_INVALID_STATE;
    }

    const wallpaper_io_reset_stop_disposition_t reset_disposition =
        wallpaper_io_reset_guard_stop_disposition(
            &worker->reset_guard);
    if (reset_disposition ==
        WALLPAPER_IO_RESET_STOP_CANCEL_QUEUED) {
        uint8_t pending_request;
        if (xQueueReceive(
                worker->reset_queue, &pending_request, 0) != pdTRUE ||
            !wallpaper_io_reset_guard_cancel_queued(
                &worker->reset_guard)) {
            return ESP_ERR_INVALID_STATE;
        }
    } else if (reset_disposition ==
               WALLPAPER_IO_RESET_STOP_CONSUME_COMPLETED) {
        bool ignored_result;
        (void)xSemaphoreTake(worker->reset_done, 0);
        if (!wallpaper_io_reset_guard_take_completed(
                &worker->reset_guard, &ignored_result)) {
            return ESP_ERR_INVALID_STATE;
        }
    } else if (reset_disposition !=
               WALLPAPER_IO_RESET_STOP_NONE) {
        return ESP_ERR_INVALID_STATE;
    }
    if (worker->transport_initialized) {
        const int transport_error =
            wallpaper_io_transport_cleanup_retry(
                &worker->transport_initialized,
                deinit_worker_transport, &worker->transport);
        if (transport_error != ESP_OK) {
            return (esp_err_t)transport_error;
        }
    }
    if (worker->worker_exited != NULL) {
        vSemaphoreDelete(worker->worker_exited);
    }
    if (worker->reset_done != NULL) {
        vSemaphoreDelete(worker->reset_done);
    }
    if (worker->initialization_done != NULL) {
        vSemaphoreDelete(worker->initialization_done);
    }
    if (worker->reset_lock != NULL) {
        vSemaphoreDelete(worker->reset_lock);
    }
    if (worker->reset_queue != NULL) {
        vQueueDelete(worker->reset_queue);
    }
    close_worker_nvs(worker);
    (void)eebadge_directory_blob_stream_close(
        &worker->upload_stream);
    if (worker->spiffs_mounted) {
        (void)eebadge_spiffs_unmount(&worker->spiffs);
        worker->spiffs_mounted = false;
    }
    memset(worker, 0, sizeof(*worker));
    return ESP_OK;
}

esp_err_t wallpaper_io_worker_start(
    task_wallpaper_t *business, bool persistence_available)
{
    const esp_err_t lock_error = ensure_lifecycle_lock();
    if (lock_error != ESP_OK) {
        return lock_error;
    }
    if (xSemaphoreTake(
            s_lifecycle_lock, portMAX_DELAY) != pdTRUE) {
        return ESP_FAIL;
    }
    const esp_err_t result =
        wallpaper_io_worker_start_locked(
            business, persistence_available);
    (void)xSemaphoreGive(s_lifecycle_lock);
    return result;
}

esp_err_t wallpaper_io_worker_stop(void)
{
    const TaskHandle_t current_task = xTaskGetCurrentTaskHandle();
    if ((uintptr_t)current_task ==
        atomic_load_explicit(
            &s_worker_task_identity, memory_order_acquire)) {
        return ESP_ERR_INVALID_STATE;
    }
    const esp_err_t lock_error = ensure_lifecycle_lock();
    if (lock_error != ESP_OK) {
        return lock_error;
    }
    const TickType_t timeout =
        pdMS_TO_TICKS(WALLPAPER_IO_STOP_TIMEOUT_MS);
    if (xSemaphoreTake(
            s_lifecycle_lock, timeout) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    if ((uintptr_t)current_task ==
        atomic_load_explicit(
            &s_worker_task_identity, memory_order_acquire)) {
        (void)xSemaphoreGive(s_lifecycle_lock);
        return ESP_ERR_INVALID_STATE;
    }
    const esp_err_t result = wallpaper_io_worker_stop_locked();
    (void)xSemaphoreGive(s_lifecycle_lock);
    return result;
}

bool wallpaper_io_worker_factory_reset(void)
{
    wallpaper_io_worker_t *worker = &s_worker;
    const TaskHandle_t current_task = xTaskGetCurrentTaskHandle();
    if ((uintptr_t)current_task ==
        atomic_load_explicit(
            &s_worker_task_identity, memory_order_acquire)) {
        return false;
    }
    if (ensure_lifecycle_lock() != ESP_OK) {
        return false;
    }
    const TickType_t timeout =
        pdMS_TO_TICKS(WALLPAPER_IO_RESET_TIMEOUT_MS);
    if (xSemaphoreTake(s_lifecycle_lock, timeout) != pdTRUE) {
        return false;
    }
    if (!worker->started ||
        wallpaper_io_shutdown_guard_stop_requested(
            &worker->shutdown_guard) ||
        current_task == worker->task_handle ||
        xSemaphoreTake(worker->reset_lock, timeout) != pdTRUE) {
        (void)xSemaphoreGive(s_lifecycle_lock);
        return false;
    }

    if (wallpaper_io_reset_guard_state(&worker->reset_guard) !=
        WALLPAPER_IO_RESET_IDLE) {
        bool completed_result;
        if (xSemaphoreTake(worker->reset_done, 0) == pdTRUE) {
            if (!wallpaper_io_reset_guard_take_completed(
                    &worker->reset_guard, &completed_result)) {
                (void)xSemaphoreGive(worker->reset_lock);
                (void)xSemaphoreGive(s_lifecycle_lock);
                return false;
            }
        } else {
            uint8_t pending_request;
            if (xQueueReceive(
                    worker->reset_queue, &pending_request, 0) == pdTRUE) {
                if (!wallpaper_io_reset_guard_cancel_queued(
                        &worker->reset_guard)) {
                    (void)xSemaphoreGive(worker->reset_lock);
                    (void)xSemaphoreGive(s_lifecycle_lock);
                    return false;
                }
            } else {
                (void)xSemaphoreGive(worker->reset_lock);
                (void)xSemaphoreGive(s_lifecycle_lock);
                return false;
            }
        }
    }

    const uint8_t request = 1U;
    bool result = false;
    if (!wallpaper_io_reset_guard_request(&worker->reset_guard)) {
        result = false;
    } else if (xQueueSend(
                   worker->reset_queue, &request, timeout) != pdTRUE) {
        (void)wallpaper_io_reset_guard_cancel_queued(
            &worker->reset_guard);
    } else {
        xTaskNotifyGive(worker->task_handle);
        if (xSemaphoreTake(
                   worker->reset_done, timeout) == pdTRUE) {
            (void)wallpaper_io_reset_guard_take_completed(
                &worker->reset_guard, &result);
        } else {
            uint8_t pending_request;
            if (xQueueReceive(
                    worker->reset_queue, &pending_request, 0) == pdTRUE) {
                (void)wallpaper_io_reset_guard_cancel_queued(
                    &worker->reset_guard);
            }
        }
    }
    (void)xSemaphoreGive(worker->reset_lock);
    (void)xSemaphoreGive(s_lifecycle_lock);
    return result;
}
#endif /* WALLPAPER_IO_WORKER_HOST_TEST */
