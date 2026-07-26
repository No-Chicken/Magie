#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define EEBADGE_STORAGE_KEY_MAX_BYTES 63U

typedef struct {
    bool (*open_staging)(void *ctx, const char *key, uint32_t size);
    bool (*append)(void *ctx, const char *key, uint32_t offset,
                   const uint8_t *bytes, size_t length);
    bool (*read)(void *ctx, const char *key, uint32_t offset,
                 uint8_t *bytes, size_t length);
    bool (*sync)(void *ctx, const char *key);
    bool (*rename)(void *ctx, const char *from, const char *to);
    bool (*remove)(void *ctx, const char *key);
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

#ifdef ESP_PLATFORM
typedef struct {
    const char *base_path;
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
