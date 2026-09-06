#ifndef FAKE_WALLPAPER_STORAGE_H
#define FAKE_WALLPAPER_STORAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "eebadge/storage.h"

#define FAKE_WALLPAPER_BLOB_LIMIT 160U
#define FAKE_WALLPAPER_BLOB_BYTES 512U
#define FAKE_WALLPAPER_KV_LIMIT 8U
#define FAKE_WALLPAPER_KV_BYTES 2048U
#define FAKE_WALLPAPER_FAILURE_SEQUENCE_LIMIT 8U

typedef enum {
    FAKE_WALLPAPER_FAIL_NONE = 0,
    FAKE_WALLPAPER_FAIL_STAGING_SYNC,
    FAKE_WALLPAPER_FAIL_DIGEST_READ,
    FAKE_WALLPAPER_FAIL_IMMUTABLE_RENAME,
    FAKE_WALLPAPER_FAIL_MANIFEST_WRITE,
    FAKE_WALLPAPER_FAIL_MANIFEST_READBACK,
    FAKE_WALLPAPER_FAIL_PUBLISH,
    FAKE_WALLPAPER_FAIL_EVICTED_DELETE,
    FAKE_WALLPAPER_FAIL_LIST,
    FAKE_WALLPAPER_FAIL_SECOND_LIST,
    FAKE_WALLPAPER_FAIL_IMMUTABLE_PARTIAL,
    FAKE_WALLPAPER_FAIL_IMMUTABLE_SOURCE_DELETE,
    FAKE_WALLPAPER_FAIL_DISCARD_REOPEN,
    FAKE_WALLPAPER_FAIL_KV_PROBE,
    FAKE_WALLPAPER_FAIL_OPEN_FULL,
    FAKE_WALLPAPER_FAIL_APPEND_FULL,
    FAKE_WALLPAPER_FAIL_SYNC_FULL,
    FAKE_WALLPAPER_FAIL_ADOPT_FULL,
} fake_wallpaper_failure_t;

typedef struct {
    char key[64];
    uint8_t bytes[FAKE_WALLPAPER_BLOB_BYTES];
    size_t length;
    size_t stored_length;
    bool occupied;
    bool durable;
    bool zero_padded;
} fake_wallpaper_blob_t;

typedef struct {
    char key[EEBADGE_PERSISTED_KEY_MAX_CHARS + 1U];
    uint8_t bytes[FAKE_WALLPAPER_KV_BYTES];
    size_t length;
    bool occupied;
} fake_wallpaper_kv_record_t;

typedef struct {
    fake_wallpaper_blob_t blobs[FAKE_WALLPAPER_BLOB_LIMIT];
    fake_wallpaper_kv_record_t persisted[FAKE_WALLPAPER_KV_LIMIT];
    fake_wallpaper_kv_record_t working[FAKE_WALLPAPER_KV_LIMIT];
    fake_wallpaper_failure_t failure;
    fake_wallpaper_failure_t
        failure_sequence[FAKE_WALLPAPER_FAILURE_SEQUENCE_LIMIT];
    size_t failure_sequence_count;
    size_t failure_sequence_index;
    size_t blob_backend_calls;
    size_t kv_backend_calls;
    bool kv_set_pending;
    bool kv_open;
    size_t failure_list_calls;
    size_t discard_calls;
    uint64_t total_bytes;
    eebadge_blob_last_error_t blob_last_error;
    char last_kv_key[EEBADGE_PERSISTED_KEY_MAX_CHARS + 1U];
} fake_wallpaper_storage_t;

void fake_wallpaper_storage_init(fake_wallpaper_storage_t *storage);
void fake_wallpaper_storage_set_geometry(
    fake_wallpaper_storage_t *storage, uint64_t total_bytes);
eebadge_blob_store_t fake_wallpaper_blob_store(
    fake_wallpaper_storage_t *storage);
eebadge_kv_store_t fake_wallpaper_kv_store(
    fake_wallpaper_storage_t *storage);
void fake_wallpaper_storage_fail_once(
    fake_wallpaper_storage_t *storage, fake_wallpaper_failure_t failure);
void fake_wallpaper_storage_fail_sequence(
    fake_wallpaper_storage_t *storage,
    const fake_wallpaper_failure_t *failures, size_t count);
void fake_wallpaper_storage_reboot(fake_wallpaper_storage_t *storage);
bool fake_wallpaper_storage_blob_exists(
    const fake_wallpaper_storage_t *storage, const char *key);
bool fake_wallpaper_storage_remove_blob(
    fake_wallpaper_storage_t *storage, const char *key);
bool fake_wallpaper_storage_corrupt_manifest(
    fake_wallpaper_storage_t *storage, unsigned slot, size_t offset);
bool fake_wallpaper_storage_put_blob(
    fake_wallpaper_storage_t *storage, const char *key,
    const uint8_t *bytes, size_t length);
bool fake_wallpaper_storage_stage_zero_padded_blob(
    fake_wallpaper_storage_t *storage, const char *key,
    const uint8_t *prefix, size_t prefix_length, size_t logical_length);
bool fake_wallpaper_storage_resize_blob(
    fake_wallpaper_storage_t *storage, const char *key, size_t length);
bool fake_wallpaper_storage_corrupt_blob(
    fake_wallpaper_storage_t *storage, const char *key, size_t offset);
bool fake_wallpaper_storage_set_manifest(
    fake_wallpaper_storage_t *storage, unsigned slot,
    const uint8_t *bytes, size_t length);

#endif
