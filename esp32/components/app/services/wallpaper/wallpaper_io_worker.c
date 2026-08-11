#ifdef WALLPAPER_IO_WORKER_HOST_TEST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "wallpaper_transfer_service.h"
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
#include "wallpaper_io_radio_start.h"
#include "eebadge/wallpaper_animation.h"
#include "wallpaper_io_reset_guard.h"
#include "wallpaper_io_shutdown_guard.h"
#include "wallpaper_owner_store.h"
#include "wallpaper_protocol.h"
#include "wallpaper_repository.h"
#include "wallpaper_transfer_service.h"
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
    wallpaper_io_playback_stop(transfer);
}

static void wallpaper_io_playback_radio_stop(
    wallpaper_transfer_service_t *transfer)
{
    wallpaper_io_playback_stop(transfer);
}

static void wallpaper_io_playback_session_replace(
    wallpaper_transfer_service_t *transfer)
{
    wallpaper_io_playback_stop(transfer);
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
        allocation_ctx, WALLPAPER_ANIMATION_FRAME_BYTES, true);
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
    const wallpaper_animation_status_t status = validate(
        source, work_buffer, WALLPAPER_ANIMATION_FRAME_BYTES, scratch,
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

#ifndef WALLPAPER_IO_WORKER_HOST_TEST

#define WALLPAPER_IO_LEGACY_NVS_NAMESPACE "wallpaper"
#define WALLPAPER_IO_REPOSITORY_NVS_NAMESPACE "wp_repo"
#define WALLPAPER_IO_AUTH_NVS_NAMESPACE "wp_auth"
#define WALLPAPER_IO_BLOB_PATH "/wallpapers"
#define WALLPAPER_IO_BLOB_PARTITION "storage"
#define WALLPAPER_IO_UPLOAD_KEY "wp_upload.tmp"
#define WALLPAPER_IO_LOGICAL_WINDOW 4U
#define WALLPAPER_IO_BUILTIN_ID_BASE UINT32_C(0x80000000)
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
    wallpaper_repository_config_t repository_config;
    eebadge_spiffs_context_t spiffs;
    eebadge_nvs_context_t legacy_nvs;
    eebadge_nvs_context_t repository_nvs;
    eebadge_nvs_context_t auth_nvs;
    eebadge_blob_store_t blobs;
    eebadge_directory_blob_stream_t upload_stream;
    eebadge_kv_store_t repository_kv;
    eebadge_kv_store_t auth_kv;
    wallpaper_transfer_storage_error_t last_storage_error;
    TaskHandle_t task_handle;
    QueueHandle_t reset_queue;
    SemaphoreHandle_t reset_lock;
    SemaphoreHandle_t reset_done;
    SemaphoreHandle_t initialization_done;
    SemaphoreHandle_t worker_exited;
    esp_err_t initialization_error;
    uint64_t active_session_epoch;
    wallpaper_io_reset_guard_t reset_guard;
    wallpaper_io_shutdown_guard_t shutdown_guard;
    bool spiffs_mounted;
    bool legacy_nvs_open;
    bool repository_nvs_open;
    bool auth_nvs_open;
    bool persistence_available;
    bool transport_initialized;
    bool worker_exit_observed;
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

static wallpaper_transfer_storage_error_t current_blob_error(
    const wallpaper_io_worker_t *worker)
{
    return eebadge_blob_last_error(&worker->blobs) ==
                   EEBADGE_STORAGE_ERROR_FULL
               ? WALLPAPER_TRANSFER_STORAGE_FULL
               : WALLPAPER_TRANSFER_STORAGE_IO;
}

static uint16_t storage_repository_count(void *ctx)
{
    return repository_count(ctx);
}

static bool storage_begin(
    void *ctx, uint32_t transfer_id, uint32_t total_length)
{
    (void)transfer_id;
    wallpaper_io_worker_t *worker = ctx;
    if (!eebadge_directory_blob_stream_close(&worker->upload_stream) ||
        !eebadge_blob_remove(
            &worker->blobs, WALLPAPER_IO_UPLOAD_KEY)) {
        worker->last_storage_error = current_blob_error(worker);
        return false;
    }
    const wallpaper_repository_reserve_result_t reserved =
        wallpaper_repository_reserve(
            &worker->repository, total_length,
            task_wallpaper_selected_item_id(worker->business));
    if (reserved != WALLPAPER_REPOSITORY_RESERVE_OK) {
        worker->last_storage_error =
            reserved == WALLPAPER_REPOSITORY_RESERVE_FULL
                ? WALLPAPER_TRANSFER_STORAGE_FULL
                : WALLPAPER_TRANSFER_STORAGE_IO;
        return false;
    }
    if (!eebadge_directory_blob_stream_open(
            &worker->upload_stream, &worker->spiffs.directory,
            WALLPAPER_IO_UPLOAD_KEY, total_length)) {
        worker->last_storage_error = current_blob_error(worker);
        (void)wallpaper_repository_release_reservation(
            &worker->repository);
        return false;
    }
    return true;
}

static bool storage_append(
    void *ctx, uint32_t offset,
    const uint8_t *bytes, uint16_t length)
{
    wallpaper_io_worker_t *worker = ctx;
    if (!eebadge_directory_blob_stream_append(
            &worker->upload_stream, offset, bytes, length)) {
        worker->last_storage_error = current_blob_error(worker);
        return false;
    }
    return true;
}

static bool storage_sync(void *ctx)
{
    wallpaper_io_worker_t *worker = ctx;
    if (!eebadge_directory_blob_stream_sync(
            &worker->upload_stream)) {
        worker->last_storage_error = current_blob_error(worker);
        return false;
    }
    return true;
}

static size_t storage_read(
    void *ctx, uint32_t offset, uint8_t *bytes, size_t length)
{
    wallpaper_io_worker_t *worker = ctx;
    if (!eebadge_directory_blob_stream_read(
            &worker->upload_stream, offset, bytes, length)) {
        worker->last_storage_error = current_blob_error(worker);
        return 0U;
    }
    return length;
}

static size_t animation_source_read_at(
    void *ctx, uint32_t offset, uint8_t *bytes, size_t length)
{
    return storage_read(ctx, offset, bytes, length);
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
    return wallpaper_io_validate_animation(
        metadata, &source, animation_allocate, animation_release, NULL,
        wallpaper_animation_validate);
}

static void storage_cooperate(void *ctx)
{
    (void)ctx;
    vTaskDelay(1U);
}

static bool commit_static_staging(
    void *ctx, const wallpaper_commit_metadata_t *metadata,
    uint32_t *item_id)
{
    wallpaper_io_worker_t *worker = ctx;
    char title[WALLPAPER_NAME_MAX_BYTES + 1U] = {0};
    memcpy(title, metadata->name, metadata->name_length);
    return wallpaper_repository_commit_verified_staging(
        &worker->repository, WALLPAPER_IO_UPLOAD_KEY, title,
        metadata->total_length, metadata->sha256, item_id);
}

static bool commit_media_staging(
    void *ctx, const wallpaper_commit_metadata_t *metadata,
    const wallpaper_repository_media_t *media, uint32_t *item_id)
{
    wallpaper_io_worker_t *worker = ctx;
    char title[WALLPAPER_NAME_MAX_BYTES + 1U] = {0};
    memcpy(title, metadata->name, metadata->name_length);
    return wallpaper_repository_commit_verified_media_staging(
        &worker->repository, WALLPAPER_IO_UPLOAD_KEY, title,
        metadata->total_length, metadata->sha256, media, item_id);
}

static bool storage_commit(
    void *ctx, const wallpaper_commit_metadata_t *metadata,
    uint32_t *item_id)
{
    wallpaper_io_worker_t *worker = ctx;
    if (metadata == NULL || item_id == NULL ||
        (metadata->media_kind == WALLPAPER_PROTOCOL_MEDIA_STATIC &&
         metadata->total_length != WALLPAPER_CANONICAL_TOTAL_LENGTH) ||
        metadata->name_length > WALLPAPER_NAME_MAX_BYTES) {
        worker->last_storage_error = WALLPAPER_TRANSFER_STORAGE_IO;
        return false;
    }
    if (!eebadge_directory_blob_stream_close(
            &worker->upload_stream)) {
        worker->last_storage_error = current_blob_error(worker);
        return false;
    }
    const bool committed = wallpaper_io_commit_verified_media(
        metadata, worker, commit_static_staging, commit_media_staging,
        item_id);
    if (!committed) {
        worker->last_storage_error = current_blob_error(worker);
    }
    return committed;
}

static void storage_abort(void *ctx)
{
    wallpaper_io_worker_t *worker = ctx;
    (void)eebadge_directory_blob_stream_close(
        &worker->upload_stream);
    (void)eebadge_blob_remove(
        &worker->blobs, WALLPAPER_IO_UPLOAD_KEY);
    (void)wallpaper_repository_release_reservation(
        &worker->repository);
}

static wallpaper_transfer_storage_error_t storage_last_error(void *ctx)
{
    wallpaper_io_worker_t *worker = ctx;
    return worker->last_storage_error;
}

static wallpaper_transfer_storage_port_t storage_port(
    wallpaper_io_worker_t *worker)
{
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

static bool publish_business_result(
    wallpaper_io_worker_t *worker,
    task_wallpaper_worker_result_t *result)
{
    result->session_epoch = worker->active_session_epoch;
    return worker->active_session_epoch != 0U &&
           task_wallpaper_enqueue_worker_result(
               worker->business, result);
}

static void publish_ble_state(
    wallpaper_io_worker_t *worker, uint8_t lifecycle,
    uint8_t status, uint16_t error, const char *passkey)
{
    task_wallpaper_worker_result_t result = {
        .type = TASK_WALLPAPER_RESULT_BLE_STATUS,
        .payload.ble = {
            .lifecycle = lifecycle,
            .status = status,
            .error_code = error,
        },
    };
    if (passkey != NULL) {
        (void)snprintf(
            result.payload.ble.passkey_text,
            sizeof(result.payload.ble.passkey_text), "%s", passkey);
    }
    (void)publish_business_result(worker, &result);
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
    (void)publish_business_result(worker, &result);
    if (status->state == WALLPAPER_STATE_COMMITTED &&
        status->item_id != 0U) {
        task_wallpaper_worker_result_t committed = {
            .type = TASK_WALLPAPER_RESULT_COMMIT_COMPLETE,
            .payload.commit = {.item_id = status->item_id},
        };
        (void)publish_business_result(worker, &committed);
    }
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
    return task_wallpaper_worker_command_is_current(
        start->worker->business, start->command);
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

static void close_transfer_and_release(
    wallpaper_io_worker_t *worker)
{
    if (worker == NULL) {
        return;
    }
    wallpaper_io_playback_teardown(&worker->transfer);
    (void)wallpaper_transfer_service_close(&worker->transfer);
    release_transfer_owner_if_no_staging(worker);
    (void)refresh_storage_info(worker);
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
        const wallpaper_transfer_result_t result =
            wallpaper_transfer_service_begin(
                &worker->transfer, peer, frame.transfer_id,
                &frame.body.begin, now_seconds());
        publish_transfer_result(worker, &result);
        release_transfer_owner_if_no_staging(worker);
        (void)refresh_storage_info(worker);
    } else if (frame.opcode == WALLPAPER_OP_QUERY) {
        const wallpaper_transfer_result_t result =
            wallpaper_transfer_service_query(
                &worker->transfer, peer, frame.transfer_id,
                frame.version, now_seconds());
        publish_transfer_result(worker, &result);
        release_transfer_owner_if_no_staging(worker);
        (void)refresh_storage_info(worker);
    } else if (frame.opcode == WALLPAPER_OP_COMMIT) {
        const wallpaper_status_frame_t status =
            wallpaper_transfer_service_commit(
                &worker->transfer, peer, frame.transfer_id,
                frame.version, now_seconds());
        (void)publish_wire_status(worker, &status);
        publish_transfer_state(worker, &status);
        release_transfer_owner_if_no_staging(worker);
        (void)refresh_storage_info(worker);
    } else if (frame.opcode == WALLPAPER_OP_ABORT) {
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
        (void)refresh_storage_info(worker);
        return;
    }
    if (!acquire_or_hold_transfer_owner(worker)) {
        publish_delete_busy(
            worker, event->wire_header_recognized,
            &event->wire_header);
        (void)refresh_storage_info(worker);
        return;
    }
    const wallpaper_transfer_result_t result =
        wallpaper_transfer_service_data(
            &worker->transfer, transfer_peer(event),
            &frame, now_seconds());
    if (result.status_ready) {
        publish_transfer_result(worker, &result);
    } else {
        publish_transfer_state(worker, &result.status);
    }
    release_transfer_owner_if_no_staging(worker);
    (void)refresh_storage_info(worker);
}

static void handle_secured(
    wallpaper_io_worker_t *worker,
    const wallpaper_ble_event_t *event)
{
    const wallpaper_owner_decision_t decision =
        wallpaper_owner_store_authorize(
            &worker->owner_store, event->peer, event->security);
    if (decision == WALLPAPER_OWNER_DECISION_OWNER ||
        decision == WALLPAPER_OWNER_DECISION_CLAIMED) {
        wallpaper_ble_transport_authorize_connection(
            &worker->transport, event->connection_handle,
            event->connection_incarnation, event->peer, true);
        (void)publish_idle_status(worker, true);
        publish_ble_state(
            worker, APP_UI_WALLPAPER_BLE_ACTIVE,
            APP_UI_WALLPAPER_BLE_STATUS_READY,
            APP_UI_WALLPAPER_ERROR_NONE, "");
        return;
    }
    wallpaper_ble_transport_authorize_connection(
        &worker->transport, event->connection_handle,
        event->connection_incarnation, event->peer, false);
    wallpaper_ble_transport_disconnect(&worker->transport);
    const uint16_t error =
        decision == WALLPAPER_OWNER_DECISION_NOT_OWNER
            ? APP_UI_WALLPAPER_ERROR_NOT_OWNER
            : decision == WALLPAPER_OWNER_DECISION_AUTH_REQUIRED
                  ? APP_UI_WALLPAPER_ERROR_AUTH_REQUIRED
                  : APP_UI_WALLPAPER_ERROR_INTERNAL;
    publish_ble_state(
        worker, APP_UI_WALLPAPER_BLE_ACTIVE,
        APP_UI_WALLPAPER_BLE_STATUS_ERROR, error, "");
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
    (void)wallpaper_io_auth_loss_apply(
        &port, event->peer.bytes, event->peer.length);
    (void)wallpaper_ble_transport_revoke_authorized_event(
        &worker->transport, event);
}

static void handle_transport_event(
    wallpaper_io_worker_t *worker,
    const wallpaper_ble_event_t *event)
{
    if (event->session_epoch != worker->active_session_epoch ||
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
    if (event->type ==
            WALLPAPER_BLE_EVENT_AUTHENTICATION_FAILED) {
        handle_authentication_failed(worker, event);
    } else if (event->type == WALLPAPER_BLE_EVENT_SECURED) {
        handle_secured(worker, event);
    } else if (event->type == WALLPAPER_BLE_EVENT_DISCONNECTED) {
        wallpaper_transfer_service_disconnect(
            &worker->transfer, transfer_peer(event), now_seconds());
        release_transfer_owner_if_no_staging(worker);
        (void)refresh_storage_info(worker);
        publish_ble_state(
            worker, APP_UI_WALLPAPER_BLE_ACTIVE,
            APP_UI_WALLPAPER_BLE_STATUS_ADVERTISING,
            APP_UI_WALLPAPER_ERROR_NONE, "");
    } else if (event->type == WALLPAPER_BLE_EVENT_CONTROL_FRAME) {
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
    const wallpaper_entry_t *entry, size_t repository_index)
{
    memset(item, 0, sizeof(*item));
    if (entry == NULL) {
        return;
    }
    item->item_id =
        entry->built_in
            ? WALLPAPER_IO_BUILTIN_ID_BASE |
                  ((uint32_t)repository_index + 1U)
            : entry->item_id;
    item->kind = entry->built_in
                     ? APP_UI_WALLPAPER_ITEM_BUILT_IN
                     : APP_UI_WALLPAPER_ITEM_CUSTOM;
    item->available = entry->available ? 1U : 0U;
    item->media_kind = entry->media.kind;
    item->package_version = entry->media.package_version;
    item->frame_count = entry->media.frame_count;
    item->duration_ticks = entry->media.duration_ticks;
    (void)snprintf(item->name, sizeof(item->name), "%s", entry->title);
    (void)snprintf(
        item->blob_key, sizeof(item->blob_key), "%s", entry->blob_key);
}

static bool animation_item_is_available(
    const wallpaper_io_worker_t *worker, uint32_t item_id)
{
    const size_t total = wallpaper_repository_total_count(&worker->repository);
    for (size_t index = 0U; index < total; ++index) {
        const wallpaper_entry_t *entry =
            wallpaper_repository_at(&worker->repository, index);
        const uint32_t resolved_item_id =
            entry != NULL && entry->built_in
                ? WALLPAPER_IO_BUILTIN_ID_BASE | ((uint32_t)index + 1U)
                : entry != NULL ? entry->item_id : 0U;
        if (resolved_item_id == item_id) {
            return entry->available &&
                   entry->media.kind == WALLPAPER_MEDIA_ANIMATION;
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
    return publish_business_result(worker, &result);
}

static bool publish_repository_page(
    wallpaper_io_worker_t *worker, uint16_t page_offset,
    size_t total)
{
    task_wallpaper_worker_result_t result = {
        .type = TASK_WALLPAPER_RESULT_REPOSITORY_PAGE,
        .payload.repository = {
            .total_count =
                total > UINT16_MAX ? UINT16_MAX : (uint16_t)total,
            .custom_capacity =
                worker->repository_config.custom_capacity,
            .page_offset = page_offset,
        },
    };
    for (size_t index = 0U;
         index < APP_UI_WALLPAPER_PAGE_ITEMS &&
         (size_t)page_offset + index < total;
         ++index) {
        copy_entry(
            &result.payload.repository.items[index],
            wallpaper_repository_at(
                &worker->repository, (size_t)page_offset + index),
            (size_t)page_offset + index);
        ++result.payload.repository.item_count;
    }
    return publish_business_result(worker, &result);
}

static bool handle_worker_command(
    wallpaper_io_worker_t *worker,
    const task_wallpaper_worker_command_t *command)
{
    if (command->type == TASK_WALLPAPER_WORKER_RADIO_START) {
        if (!task_wallpaper_worker_command_is_current(
                worker->business, command)) {
            return false;
        }
        radio_start_context_t start_context = {
            .worker = worker,
            .command = command,
        };
        const wallpaper_io_radio_start_port_t port =
            radio_start_port(&start_context);
        wallpaper_io_radio_start_output_t output;
        const wallpaper_io_radio_start_result_t start_result =
            wallpaper_io_radio_start_execute(
                &worker->owner_store, &port,
                command->session_epoch, &output);
        if (start_result == WALLPAPER_IO_RADIO_START_STALE) {
            return false;
        }
        if (start_result != WALLPAPER_IO_RADIO_START_OK) {
            worker->active_session_epoch = command->session_epoch;
            publish_ble_state(
                worker, APP_UI_WALLPAPER_BLE_ACTIVE,
                APP_UI_WALLPAPER_BLE_STATUS_ERROR,
                APP_UI_WALLPAPER_ERROR_INTERNAL, "");
            return false;
        }
        char passkey_text[APP_UI_WALLPAPER_PASSKEY_BYTES] = {0};
        if (output.pairing) {
            (void)snprintf(
                passkey_text, sizeof(passkey_text),
                "%06" PRIu32, output.passkey);
        }
        worker->active_session_epoch = command->session_epoch;
        wallpaper_transfer_service_open(&worker->transfer);
        publish_ble_state(
            worker, APP_UI_WALLPAPER_BLE_ACTIVE,
            output.pairing ? APP_UI_WALLPAPER_BLE_STATUS_PAIRING
                           : APP_UI_WALLPAPER_BLE_STATUS_ADVERTISING,
            APP_UI_WALLPAPER_ERROR_NONE, passkey_text);
        return false;
    }
    if (command->type == TASK_WALLPAPER_WORKER_LOAD_PAGE) {
        if (!task_wallpaper_worker_command_is_current(
                worker->business, command)) {
            return false;
        }
        const size_t total =
            wallpaper_repository_total_count(&worker->repository);
        (void)publish_repository_page(
            worker, command->page_offset, total);
        return false;
    }
    if (command->type == TASK_WALLPAPER_WORKER_DELETE_ITEM) {
        if (!task_wallpaper_worker_command_is_current(
                worker->business, command)) {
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
            if (!publish_business_result(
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
        const bool delete_result_published =
            publish_business_result(worker, &result);
        if (delete_result == WALLPAPER_REPOSITORY_DELETE_OK &&
            delete_result_published) {
            const size_t total =
                wallpaper_repository_total_count(
                    &worker->repository);
            if (!publish_repository_page(worker, 0U, total)) {
                ESP_LOGD(
                    "wallpaper_io",
                    "Delete refresh dropped after session close");
            }
        }
        return false;
    }
    if (command->type == TASK_WALLPAPER_WORKER_PLAYBACK_START) {
        if (!task_wallpaper_worker_command_is_current(
                worker->business, command)) {
            return false;
        }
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
    if (command->type == TASK_WALLPAPER_WORKER_CANCEL_TRANSFER) {
        wallpaper_io_playback_close(&worker->transfer);
        (void)wallpaper_transfer_service_close(&worker->transfer);
        release_transfer_owner_if_no_staging(worker);
        return true;
    }
    if (command->type == TASK_WALLPAPER_WORKER_RADIO_STOP) {
        wallpaper_io_playback_radio_stop(&worker->transfer);
        close_transfer_and_release(worker);
        wallpaper_ble_transport_stop_advertising(&worker->transport);
        wallpaper_ble_transport_disconnect(&worker->transport);
        wallpaper_ble_transport_authorize_connection(
            &worker->transport, 0U, 0U,
            (wallpaper_owner_identity_t){0}, false);
        worker->active_session_epoch = 0U;
        return true;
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

    wallpaper_io_playback_session_replace(&worker->transfer);
    (void)wallpaper_transfer_service_close(&worker->transfer);
    worker->active_session_epoch = 0U;
    bool reset_succeeded =
        wallpaper_ble_transport_factory_reset(
            &worker->transport) &&
        wallpaper_repository_factory_reset(
            &worker->repository) &&
        wallpaper_owner_store_factory_reset(
            &worker->owner_store);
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
    uint8_t value[WALLPAPER_MANIFEST_SERIALIZED_BYTES];
    uint8_t readback[WALLPAPER_MANIFEST_SERIALIZED_BYTES];
    const bool migrated = eebadge_kv_migrate(
        &legacy, keys, sizeof(keys) / sizeof(keys[0]),
        value, readback, sizeof(value));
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
    if (transport_error != ESP_OK) {
        return transport_error;
    }
    worker->transport_initialized = true;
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
        if (wallpaper_io_shutdown_guard_stop_requested(
                &worker->shutdown_guard)) {
            break;
        }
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
        if (wallpaper_io_shutdown_guard_stop_requested(
                &worker->shutdown_guard)) {
            continue;
        }
        bool teardown = false;
        task_wallpaper_worker_command_t command;
        if (task_wallpaper_take_worker_command(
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
            worker->active_session_epoch != 0U) {
            wallpaper_ble_event_t event;
            if (wallpaper_ble_transport_take_event(
                    &worker->transport,
                    worker->active_session_epoch, &event)) {
                handle_transport_event(worker, &event);
            }
            const wallpaper_status_frame_t timeout =
                wallpaper_transfer_service_poll(
                    &worker->transfer, now_seconds());
            release_transfer_owner_if_no_staging(worker);
            if (timeout.error_code == WALLPAPER_ERROR_TIMEOUT) {
                (void)publish_wire_status(worker, &timeout);
                publish_transfer_state(worker, &timeout);
                (void)refresh_storage_info(worker);
            }
        }
        (void)ulTaskNotifyTake(
            pdTRUE, pdMS_TO_TICKS(
                        WALLPAPER_IO_WORKER_COMMAND_POLL_MS));
    }
    close_transfer_and_release(worker);
    worker->active_session_epoch = 0U;
    atomic_store_explicit(
        &s_worker_task_identity, 0U, memory_order_release);
    wallpaper_io_shutdown_guard_mark_worker_exited(
        &worker->shutdown_guard);
    (void)xSemaphoreGive(worker->worker_exited);
    vTaskDelete(NULL);
}

static void cleanup_start_failure(wallpaper_io_worker_t *worker)
{
    close_transfer_and_release(worker);
    if (worker->transport_initialized) {
        (void)wallpaper_ble_transport_deinit(&worker->transport);
        worker->transport_initialized = false;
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
}

static esp_err_t wallpaper_io_worker_start_locked(
    task_wallpaper_t *business, bool persistence_available)
{
    wallpaper_io_worker_t *worker = &s_worker;
    if (business == NULL) {
        return ESP_ERR_INVALID_ARG;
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
        cleanup_start_failure(worker);
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreate(
            worker_task, "wallpaper_io",
            WALLPAPER_IO_WORKER_STACK_BYTES, worker,
            WALLPAPER_IO_WORKER_PRIORITY,
            &worker->task_handle) != pdPASS) {
        cleanup_start_failure(worker);
        return ESP_ERR_NO_MEM;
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
        cleanup_start_failure(worker);
        return initialization_error;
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
        const esp_err_t transport_error =
            wallpaper_ble_transport_deinit(&worker->transport);
        if (transport_error != ESP_OK) {
            return transport_error;
        }
        worker->transport_initialized = false;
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
