#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "eebadge/storage.h"
#include "wallpaper_manifest.h"

#define WALLPAPER_REPOSITORY_BUILTIN_COUNT 4U
#define WALLPAPER_REPOSITORY_BUILTIN_ID_BASE UINT32_C(0x80000000)
#define WALLPAPER_REPOSITORY_SHA256_BYTES 32U
#define WALLPAPER_REPOSITORY_SCHEMA_KEY "wp_schema"
#define WALLPAPER_REPOSITORY_SCHEMA_VERSION UINT32_C(3)
#define WALLPAPER_REPOSITORY_STAGING_KEY "wp_staging.bin"
#define WALLPAPER_REPOSITORY_RESERVE_BYTES UINT64_C(65536)

typedef struct {
    uint32_t item_id;
    char id[20];
    char title[WALLPAPER_MANIFEST_TITLE_BYTES];
    char subtitle[WALLPAPER_MANIFEST_SUBTITLE_BYTES];
    char blob_key[WALLPAPER_MANIFEST_BLOB_KEY_BYTES];
    uint32_t byte_length;
    wallpaper_repository_media_t media;
    bool built_in;
    bool available;
} wallpaper_entry_t;

typedef struct {
    uint16_t custom_capacity;
    const char *blob_directory;
} wallpaper_repository_config_t;

typedef enum {
    WALLPAPER_REPOSITORY_DELETE_OK = 0,
    WALLPAPER_REPOSITORY_DELETE_NOT_FOUND,
    WALLPAPER_REPOSITORY_DELETE_STORAGE_IO,
} wallpaper_repository_delete_result_t;

typedef enum {
    WALLPAPER_REPOSITORY_RESERVE_OK = 0,
    WALLPAPER_REPOSITORY_RESERVE_BUSY,
    WALLPAPER_REPOSITORY_RESERVE_FULL,
    WALLPAPER_REPOSITORY_RESERVE_IO,
    WALLPAPER_REPOSITORY_RESERVE_INVALID,
} wallpaper_repository_reserve_result_t;

typedef enum {
    WALLPAPER_REPOSITORY_COMMIT_SUCCEEDED = 0,
    /* Failure with the original staging key confirmed durable for retry. */
    WALLPAPER_REPOSITORY_COMMIT_FAILED_STAGING_PRESERVED,
    /*
     * Failure where the original staging key cannot be confirmed. The caller
     * must not unlink: an adopted orphan may be the only durable recovery
     * copy and is left for repository-open namespace cleanup.
     */
    WALLPAPER_REPOSITORY_COMMIT_FAILED_STAGING_UNCONFIRMED,
} wallpaper_repository_commit_result_t;

typedef struct {
    uint64_t total_bytes;
    uint64_t used_bytes;
    uint64_t free_bytes;
    uint64_t reclaimable_bytes;
    uint64_t max_acceptable_bytes;
    uint64_t generation;
    uint64_t staging_expected_bytes;
    uint64_t committed_blob_bytes;
    uint16_t item_count;
    uint16_t item_limit;
    bool geometry_valid;
    bool reservation_active;
    bool cleanup_pending;
} wallpaper_repository_space_t;

typedef struct {
    eebadge_blob_store_t blobs;
    eebadge_kv_store_t kv;
    wallpaper_repository_config_t config;
    wallpaper_manifest_t manifest;
    uint8_t manifest_publish_encode[WALLPAPER_MANIFEST_SERIALIZED_BYTES];
    uint8_t manifest_publish_readback[WALLPAPER_MANIFEST_SERIALIZED_BYTES];
    wallpaper_manifest_t manifest_publish_decoded;
    wallpaper_entry_t custom[WALLPAPER_MANIFEST_MAX_ITEMS];
    uint32_t hidden_builtin_mask;
    uint8_t active_manifest_slot;
    bool item_id_exhausted;
    bool cleanup_pending;
    bool reservation_active;
    uint32_t reservation_expected_bytes;
    uint32_t reservation_protected_item_id;
    uint32_t reservation_duplicate_item_id;
    uint32_t catalog_revision;
} wallpaper_repository_t;

void wallpaper_repository_default_config(
    wallpaper_repository_config_t *config);
bool wallpaper_repository_open(
    wallpaper_repository_t *repository,
    const eebadge_blob_store_t *blobs,
    const eebadge_kv_store_t *kv,
    const wallpaper_repository_config_t *config);
wallpaper_repository_space_t wallpaper_repository_space(
    const wallpaper_repository_t *repository, uint32_t protected_item_id);
wallpaper_repository_reserve_result_t wallpaper_repository_reserve(
    wallpaper_repository_t *repository, uint32_t incoming_bytes,
    const uint8_t digest[WALLPAPER_REPOSITORY_SHA256_BYTES],
    uint32_t protected_item_id);
bool wallpaper_repository_release_reservation(
    wallpaper_repository_t *repository);
bool wallpaper_repository_add(
    wallpaper_repository_t *repository, const char *title,
    const uint8_t *bytes, size_t length,
    const uint8_t digest[WALLPAPER_REPOSITORY_SHA256_BYTES],
    uint32_t *item_id);
/*
 * Atomically adopts a durable staging blob whose length and digest have
 * already been verified by the caller. The source key is consumed on
 * success, avoiding a second whole-image copy through RAM and SPIFFS. The
 * result variants distinguish a confirmed retryable staging key from a
 * failure where only unreferenced durable recovery content may remain.
 */
bool wallpaper_repository_commit_verified_staging(
    wallpaper_repository_t *repository, const char *staging_key,
    const char *title, size_t length,
    const uint8_t digest[WALLPAPER_REPOSITORY_SHA256_BYTES],
    uint32_t *item_id);
wallpaper_repository_commit_result_t
wallpaper_repository_commit_verified_staging_result(
    wallpaper_repository_t *repository, const char *staging_key,
    const char *title, size_t length,
    const uint8_t digest[WALLPAPER_REPOSITORY_SHA256_BYTES],
    uint32_t *item_id);
bool wallpaper_repository_commit_verified_media_staging(
    wallpaper_repository_t *repository, const char *staging_key,
    const char *title, size_t length,
    const uint8_t digest[WALLPAPER_REPOSITORY_SHA256_BYTES],
    const wallpaper_repository_media_t *media, uint32_t *item_id);
wallpaper_repository_commit_result_t
wallpaper_repository_commit_verified_media_staging_result(
    wallpaper_repository_t *repository, const char *staging_key,
    const char *title, size_t length,
    const uint8_t digest[WALLPAPER_REPOSITORY_SHA256_BYTES],
    const wallpaper_repository_media_t *media, uint32_t *item_id);
size_t wallpaper_repository_custom_count(
    const wallpaper_repository_t *repository);
size_t wallpaper_repository_total_count(
    const wallpaper_repository_t *repository);
const wallpaper_entry_t *wallpaper_repository_custom_at(
    const wallpaper_repository_t *repository, size_t index);
const wallpaper_entry_t *wallpaper_repository_at(
    const wallpaper_repository_t *repository, size_t index);
uint32_t wallpaper_repository_catalog_revision(
    const wallpaper_repository_t *repository);
size_t wallpaper_repository_catalog_count(
    const wallpaper_repository_t *repository);
const wallpaper_entry_t *wallpaper_repository_catalog_at(
    const wallpaper_repository_t *repository, size_t visible_index);
bool wallpaper_repository_read(
    const wallpaper_repository_t *repository, uint32_t item_id,
    uint32_t offset, uint8_t *bytes, size_t length);
wallpaper_repository_delete_result_t wallpaper_repository_delete(
    wallpaper_repository_t *repository, uint32_t item_id);

/*
 * Internal lifecycle operation; deliberately not exposed through UI commands.
 * A successful reset starts a new identity epoch at item ID 1 only after all
 * custom/staging blobs and both manifests have been removed.
 */
bool wallpaper_repository_factory_reset(wallpaper_repository_t *repository);

/* Built-in compatibility surface used by the current Wallpaper task. */
size_t wallpaper_repository_count(void);
const wallpaper_entry_t *wallpaper_repository_get(size_t index);
