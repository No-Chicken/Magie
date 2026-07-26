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
    FAKE_WALLPAPER_FAIL_IMMUTABLE_SOURCE_DELETE
} fake_wallpaper_failure_t;

typedef struct {
    char key[64];
    uint8_t bytes[FAKE_WALLPAPER_BLOB_BYTES];
    size_t length;
    bool occupied;
    bool durable;
} fake_wallpaper_blob_t;

typedef struct {
    char key[16];
    uint8_t bytes[FAKE_WALLPAPER_KV_BYTES];
    size_t length;
    bool occupied;
} fake_wallpaper_kv_record_t;

typedef struct {
    fake_wallpaper_blob_t blobs[FAKE_WALLPAPER_BLOB_LIMIT];
    fake_wallpaper_kv_record_t persisted[FAKE_WALLPAPER_KV_LIMIT];
    fake_wallpaper_kv_record_t working[FAKE_WALLPAPER_KV_LIMIT];
    fake_wallpaper_failure_t failure;
    size_t blob_backend_calls;
    size_t kv_backend_calls;
    bool manifest_set_pending;
    size_t failure_list_calls;
} fake_wallpaper_storage_t;

void fake_wallpaper_storage_init(fake_wallpaper_storage_t *storage);
eebadge_blob_store_t fake_wallpaper_blob_store(
    fake_wallpaper_storage_t *storage);
eebadge_kv_store_t fake_wallpaper_kv_store(
    fake_wallpaper_storage_t *storage);
void fake_wallpaper_storage_fail_once(
    fake_wallpaper_storage_t *storage, fake_wallpaper_failure_t failure);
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
bool fake_wallpaper_storage_resize_blob(
    fake_wallpaper_storage_t *storage, const char *key, size_t length);
bool fake_wallpaper_storage_corrupt_blob(
    fake_wallpaper_storage_t *storage, const char *key, size_t offset);
bool fake_wallpaper_storage_set_manifest(
    fake_wallpaper_storage_t *storage, unsigned slot,
    const uint8_t *bytes, size_t length);

#endif
