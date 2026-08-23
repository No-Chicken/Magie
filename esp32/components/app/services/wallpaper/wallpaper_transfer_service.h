#ifndef EEBADGE_WALLPAPER_TRANSFER_SERVICE_H
#define EEBADGE_WALLPAPER_TRANSFER_SERVICE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "wallpaper_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WALLPAPER_TRANSFER_OWNER_ID_MAX_BYTES 32U
#define WALLPAPER_TRANSFER_REPLAY_BUFFER_BYTES 256U
#define WALLPAPER_TRANSFER_VERIFY_BUFFER_BYTES 4096U
#define WALLPAPER_TRANSFER_MAX_DATA_BYTES \
    (UINT16_MAX - WALLPAPER_DATA_FIXED_PAYLOAD_BYTES)

typedef enum {
    WALLPAPER_TRANSFER_STORAGE_IO = 1,
    WALLPAPER_TRANSFER_STORAGE_FULL = 2
} wallpaper_transfer_storage_error_t;

typedef enum {
    WALLPAPER_TRANSFER_STORAGE_COMMIT_SUCCEEDED = 0,
    /*
     * The provider closed its staging access and released any reservation,
     * but deliberately did not unlink physical staging if it still exists.
     */
    WALLPAPER_TRANSFER_STORAGE_COMMIT_FAILED_PRESERVE_STAGING,
    /*
     * The provider released access/reservation but cannot confirm the original
     * staging key survived. Durable recovery content may remain elsewhere.
     */
    WALLPAPER_TRANSFER_STORAGE_COMMIT_FAILED_STAGING_UNCONFIRMED,
} wallpaper_transfer_storage_commit_result_t;

typedef enum {
    WALLPAPER_MEDIA_VALID = 0,
    WALLPAPER_MEDIA_INVALID,
    WALLPAPER_MEDIA_RESOURCE_LIMIT,
    WALLPAPER_MEDIA_IO,
    WALLPAPER_MEDIA_INTERNAL,
} wallpaper_media_validation_result_t;

typedef struct {
    uint32_t transfer_id;
    uint32_t total_length;
    uint8_t sha256[WALLPAPER_SHA256_BYTES];
    uint8_t name[WALLPAPER_NAME_MAX_BYTES];
    uint8_t name_length;
    wallpaper_protocol_media_kind_t media_kind;
    uint16_t frame_count;
    uint8_t package_version;
    uint32_t total_duration_ticks;
    uint8_t tile_width;
    uint8_t tile_height;
    uint8_t protocol_version;
} wallpaper_commit_metadata_t;

typedef struct {
    wallpaper_media_validation_result_t (*validate_media)(
        void *ctx, const wallpaper_commit_metadata_t *metadata);
    void *ctx;
} wallpaper_media_validator_port_t;

typedef struct {
    bool (*begin)(
        void *ctx, uint32_t transfer_id, uint32_t total_length,
        const uint8_t sha256[WALLPAPER_SHA256_BYTES]);
    bool (*append)(void *ctx, uint32_t offset,
                   const uint8_t *bytes, uint16_t length);
    bool (*sync)(void *ctx);
    /*
     * Returns the actual byte count. Exactly length is success. Zero is a
     * classified failure and requires one last_error query; a positive short
     * read is FLASH_IO; a result greater than length is INTERNAL.
     */
    size_t (*read)(
        void *ctx, uint32_t offset, uint8_t *bytes, size_t length);
    /*
     * Called after each successful verification read so platform storage can
     * yield to watchdog-observed idle and transport tasks.
     */
    void (*cooperate)(void *ctx);
    /*
     * Success is durable and must publish a nonzero item_id. On failure the
     * provider must close staging access, release its reservation, leave
     * physical staging untouched if it remains, and leave item_id zero. The
     * service treats a success-with-zero provider violation as terminal
     * INTERNAL without aborting the already committed item.
     */
    wallpaper_transfer_storage_commit_result_t (*commit)(
        void *ctx, const wallpaper_commit_metadata_t *metadata,
        uint32_t *item_id);
    /* True only when unfinished physical staging is absent. Idempotent. */
    bool (*abort)(void *ctx);
    /*
     * Required failure discriminator. The service calls it exactly once and
     * only immediately after one of the bool callbacks returns false, commit
     * returns its failure result, or a sized read returns zero. Unknown values map to
     * WALLPAPER_ERROR_INTERNAL.
     */
    wallpaper_transfer_storage_error_t (*last_error)(void *ctx);
    uint16_t (*repository_count)(void *ctx);
    void *ctx;
} wallpaper_transfer_storage_port_t;

typedef struct {
    bool authenticated;
    uint8_t identity[WALLPAPER_TRANSFER_OWNER_ID_MAX_BYTES];
    uint8_t identity_length;
} wallpaper_transfer_peer_t;

typedef struct {
    uint16_t logical_window;
    uint16_t repository_count;
    uint16_t repository_capacity;
    wallpaper_media_validator_port_t media_validator;
} wallpaper_transfer_config_t;

typedef struct {
    wallpaper_status_frame_t status;
    bool status_ready;
    uint64_t grant_token;
} wallpaper_transfer_result_t;

typedef struct {
    wallpaper_transfer_storage_port_t storage;
    wallpaper_media_validator_port_t media_validator;
    wallpaper_commit_metadata_t metadata;
    uint8_t owner_identity[WALLPAPER_TRANSFER_OWNER_ID_MAX_BYTES];
    uint8_t owner_identity_length;
    uint16_t logical_window;
    uint16_t window_credits;
    uint16_t repository_count;
    uint16_t repository_capacity;
    uint8_t negotiated_protocol_version;
    uint32_t transfer_id;
    uint32_t next_offset;
    uint32_t last_offset;
    uint32_t last_crc32;
    uint16_t last_length;
    uint64_t disconnected_at_seconds;
    uint64_t grant_token_counter;
    uint64_t pending_grant_token;
    wallpaper_status_frame_t pending_cleanup_status;
    bool wallpaper_open;
    bool playback_active;
    bool staging_live;
    bool has_last_frame;
    bool grant_pending;
    bool disconnected;
    bool cleanup_pending;
} wallpaper_transfer_service_t;

bool wallpaper_transfer_service_init(
    wallpaper_transfer_service_t *service,
    const wallpaper_transfer_storage_port_t *storage,
    const wallpaper_transfer_config_t *config);

void wallpaper_transfer_service_open(wallpaper_transfer_service_t *service);

wallpaper_status_frame_t wallpaper_transfer_service_close(
    wallpaper_transfer_service_t *service);

wallpaper_transfer_result_t wallpaper_transfer_service_begin(
    wallpaper_transfer_service_t *service,
    wallpaper_transfer_peer_t peer, uint32_t transfer_id,
    const wallpaper_begin_frame_t *frame, uint64_t now_seconds);

wallpaper_transfer_result_t wallpaper_transfer_service_data(
    wallpaper_transfer_service_t *service,
    wallpaper_transfer_peer_t peer,
    const wallpaper_data_frame_t *frame, uint64_t now_seconds);

/*
 * Called only after the Status identified by its nonzero grant token,
 * transfer_id, and next_offset has been successfully enqueued/published.
 * Returns true only when it consumes that single pending grant; stale or
 * repeated events do not add credit.
 */
bool wallpaper_transfer_service_status_published(
    wallpaper_transfer_service_t *service,
    uint64_t grant_token, uint32_t transfer_id, uint32_t next_offset);

bool wallpaper_transfer_service_set_repository_count(
    wallpaper_transfer_service_t *service,
    uint16_t repository_count);

void wallpaper_transfer_service_set_playback_active(
    wallpaper_transfer_service_t *service, bool active);

wallpaper_transfer_result_t wallpaper_transfer_service_query(
    wallpaper_transfer_service_t *service,
    wallpaper_transfer_peer_t peer, uint32_t transfer_id,
    uint8_t request_version, uint64_t now_seconds);

wallpaper_status_frame_t wallpaper_transfer_service_commit(
    wallpaper_transfer_service_t *service,
    wallpaper_transfer_peer_t peer, uint32_t transfer_id,
    uint8_t request_version, uint64_t now_seconds);

wallpaper_status_frame_t wallpaper_transfer_service_abort(
    wallpaper_transfer_service_t *service,
    wallpaper_transfer_peer_t peer, uint32_t transfer_id,
    uint8_t request_version, uint64_t now_seconds);

/*
 * Removes only an unfinished transfer. Wallpaper lifecycle, playback, and
 * committed repository metadata remain unchanged.
 */
bool wallpaper_transfer_service_abort_staging_only(
    wallpaper_transfer_service_t *service);

void wallpaper_transfer_service_disconnect(
    wallpaper_transfer_service_t *service,
    wallpaper_transfer_peer_t peer, uint64_t now_seconds);

wallpaper_status_frame_t wallpaper_transfer_service_poll(
    wallpaper_transfer_service_t *service, uint64_t now_seconds);

bool wallpaper_transfer_service_authentication_failed(
    wallpaper_transfer_service_t *service,
    const uint8_t *identity, uint8_t identity_length,
    wallpaper_status_frame_t *status);

wallpaper_status_frame_t wallpaper_transfer_service_factory_reset(
    wallpaper_transfer_service_t *service,
    uint16_t repository_count, uint16_t repository_capacity);

#ifdef __cplusplus
}
#endif

#endif
