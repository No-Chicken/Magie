#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define EEBADGE_STORAGE_KEY_MAX_BYTES 63U
#define EEBADGE_STORAGE_CLAIM_KEY "eebadge_claim.lock"

typedef bool (*eebadge_blob_visitor_t)(
    void *ctx, const char *key, uint32_t size);

typedef struct {
    bool (*open_staging)(void *ctx, const char *key, uint32_t size);
    bool (*append)(void *ctx, const char *key, uint32_t offset,
                   const uint8_t *bytes, size_t length);
    bool (*read)(void *ctx, const char *key, uint32_t offset,
                 uint8_t *bytes, size_t length);
    bool (*sync)(void *ctx, const char *key);
    bool (*rename)(void *ctx, const char *from, const char *to);
    bool (*remove)(void *ctx, const char *key);
    bool (*list)(void *ctx, eebadge_blob_visitor_t visitor, void *visitor_ctx);
    const char *directory;
    void *ctx;
} eebadge_blob_store_t;

typedef struct {
    bool (*get)(void *ctx, const char *key, void *value, size_t *length);
    bool (*set)(void *ctx, const char *key,
                const void *value, size_t length);
    bool (*erase)(void *ctx, const char *key);
    bool (*commit)(void *ctx);
    void *ctx;
} eebadge_kv_store_t;

bool eebadge_storage_key_is_valid(const char *key);
bool eebadge_blob_open_staging(
    const eebadge_blob_store_t *store, const char *key, uint32_t size);
bool eebadge_blob_append(
    const eebadge_blob_store_t *store, const char *key, uint32_t offset,
    const uint8_t *bytes, size_t length);
bool eebadge_blob_read(
    const eebadge_blob_store_t *store, const char *key, uint32_t offset,
    uint8_t *bytes, size_t length);
bool eebadge_blob_sync(
    const eebadge_blob_store_t *store, const char *key);
bool eebadge_blob_rename(
    const eebadge_blob_store_t *store, const char *from, const char *to);
bool eebadge_blob_remove(
    const eebadge_blob_store_t *store, const char *key);
bool eebadge_blob_list(
    const eebadge_blob_store_t *store,
    eebadge_blob_visitor_t visitor, void *visitor_ctx);
bool eebadge_blob_store_directory_matches(
    const eebadge_blob_store_t *store, const char *directory);

typedef int (*eebadge_directory_close_fn_t)(void *file);

typedef struct {
    char base_path[128];
    size_t filesystem_calls;
    eebadge_directory_close_fn_t sync_close;
} eebadge_directory_context_t;

/*
 * The directory is exclusively owned by the Wallpaper I/O worker. Immutable
 * publication additionally uses a filesystem-visible exclusive-create claim,
 * so separate contexts for the same directory cannot race no-replace rename.
 */
bool eebadge_directory_context_init(
    eebadge_directory_context_t *context, const char *base_path);
typedef struct {
    int descriptor;
    bool held;
} eebadge_directory_claim_t;
bool eebadge_directory_claim_acquire(
    eebadge_directory_context_t *context,
    eebadge_directory_claim_t *claim);
bool eebadge_directory_claim_release(
    eebadge_directory_context_t *context,
    eebadge_directory_claim_t *claim);
void eebadge_directory_context_set_sync_close(
    eebadge_directory_context_t *context,
    eebadge_directory_close_fn_t close_fn);
eebadge_blob_store_t eebadge_directory_blob_store(
    eebadge_directory_context_t *context);

#ifdef ESP_PLATFORM
typedef struct {
    eebadge_directory_context_t directory;
} eebadge_spiffs_context_t;

bool eebadge_spiffs_mount(
    eebadge_spiffs_context_t *context, const char *base_path,
    const char *partition_label);
eebadge_blob_store_t eebadge_spiffs_blob_store(
    eebadge_spiffs_context_t *context);

typedef struct {
    void *handle;
} eebadge_nvs_context_t;

bool eebadge_nvs_open(eebadge_nvs_context_t *context, const char *name);
void eebadge_nvs_close(eebadge_nvs_context_t *context);
eebadge_kv_store_t eebadge_nvs_kv_store(eebadge_nvs_context_t *context);
#endif
