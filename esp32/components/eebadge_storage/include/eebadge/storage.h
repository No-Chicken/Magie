#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdatomic.h>

#define EEBADGE_STORAGE_KEY_MAX_BYTES 63U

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

typedef struct {
    char base_path[128];
    size_t filesystem_calls;
    atomic_flag operation_lock;
} eebadge_directory_context_t;

/*
 * One context is the exclusive I/O owner for one directory. All store handles
 * for that directory must be created from this same context so mutations,
 * reads, and enumeration share its operation lock.
 */
bool eebadge_directory_context_init(
    eebadge_directory_context_t *context, const char *base_path);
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
