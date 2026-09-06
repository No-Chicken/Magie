#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define EEBADGE_STORAGE_KEY_MAX_BYTES 63U
#define EEBADGE_PERSISTED_KEY_MAX_CHARS 15U
/*
 * Immutable blob publication uses a bounded stack buffer. Keep the storage
 * adapter's only blob-sized automatic object to one 512-byte copy chunk so
 * surrounding call frames retain stack headroom.
 */
#define EEBADGE_STORAGE_PUBLISH_COPY_CHUNK_BYTES 512U

typedef bool (*eebadge_blob_visitor_t)(
    void *ctx, const char *key, uint32_t size);
typedef bool (*eebadge_blob_chunk_consumer_t)(
    void *ctx, const uint8_t *bytes, size_t length);

typedef struct {
    uint64_t total_bytes;
    uint64_t used_bytes;
} eebadge_blob_space_t;

typedef enum {
    EEBADGE_STORAGE_ERROR_NONE = 0,
    EEBADGE_STORAGE_ERROR_FULL,
    EEBADGE_STORAGE_ERROR_IO,
} eebadge_blob_last_error_t;

typedef struct {
    bool (*open_staging)(void *ctx, const char *key, uint32_t size);
    bool (*append)(void *ctx, const char *key, uint32_t offset,
                   const uint8_t *bytes, size_t length);
    bool (*read)(void *ctx, const char *key, uint32_t offset,
                 uint8_t *bytes, size_t length);
    bool (*read_sequential)(
        void *ctx, const char *key, uint32_t offset, size_t length,
        uint8_t *buffer, size_t buffer_capacity,
        eebadge_blob_chunk_consumer_t consumer, void *consumer_ctx);
    bool (*sync)(void *ctx, const char *key);
    bool (*rename)(void *ctx, const char *from, const char *to);
    bool (*adopt)(void *ctx, const char *from, const char *to);
    bool (*remove)(void *ctx, const char *key);
    bool (*list)(void *ctx, eebadge_blob_visitor_t visitor, void *visitor_ctx);
    bool (*space)(void *ctx, eebadge_blob_space_t *space);
    eebadge_blob_last_error_t (*last_error)(void *ctx);
    const char *directory;
    void *ctx;
} eebadge_blob_store_t;

typedef enum {
    EEBADGE_PROBE_PRESENT = 0,
    EEBADGE_PROBE_ABSENT,
    EEBADGE_PROBE_ERROR,
} eebadge_kv_probe_result_t;

typedef struct {
    eebadge_kv_probe_result_t (*probe)(void *ctx, const char *key);
    bool (*get)(void *ctx, const char *key, void *value, size_t *length);
    bool (*set)(void *ctx, const char *key,
                const void *value, size_t length);
    bool (*erase)(void *ctx, const char *key);
    bool (*commit)(void *ctx);
    bool (*discard_pending)(void *ctx);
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
bool eebadge_blob_read_sequential(
    const eebadge_blob_store_t *store,
    const char *key, uint32_t offset, size_t length,
    uint8_t *buffer, size_t buffer_capacity,
    eebadge_blob_chunk_consumer_t consumer, void *consumer_ctx);
bool eebadge_blob_sync(
    const eebadge_blob_store_t *store, const char *key);
bool eebadge_blob_rename(
    const eebadge_blob_store_t *store, const char *from, const char *to);
/*
 * Moves a caller-verified staging blob to a unique immutable key without
 * copying its payload. Directory contexts are caller-serialized.
 */
bool eebadge_blob_adopt(
    const eebadge_blob_store_t *store, const char *from, const char *to);
bool eebadge_blob_remove(
    const eebadge_blob_store_t *store, const char *key);
bool eebadge_blob_list(
    const eebadge_blob_store_t *store,
    eebadge_blob_visitor_t visitor, void *visitor_ctx);
bool eebadge_blob_space(
    const eebadge_blob_store_t *store, eebadge_blob_space_t *space);
eebadge_blob_last_error_t eebadge_blob_last_error(
    const eebadge_blob_store_t *store);
bool eebadge_blob_store_directory_matches(
    const eebadge_blob_store_t *store, const char *directory);

/*
 * A sync-close attempt consumes the FILE exactly once even when it reports
 * failure. The caller must not retry fclose or otherwise reuse the handle.
 */
typedef int (*eebadge_directory_close_fn_t)(void *file);

typedef struct {
    int (*read)(void *ctx, int descriptor, void *bytes, unsigned length);
    int (*write)(
        void *ctx, int descriptor, const void *bytes, unsigned length);
    int (*sync)(void *ctx, int descriptor);
    /*
     * A close attempt consumes the descriptor exactly once, including when
     * the callback reports failure. Callers must never retry that descriptor.
     */
    int (*close)(void *ctx, int descriptor);
    int (*remove)(void *ctx, const char *path);
    void *ctx;
} eebadge_directory_publish_ops_t;

typedef struct {
    char base_path[128];
    char partition_label[17];
    eebadge_blob_last_error_t last_error;
    size_t filesystem_calls;
    eebadge_directory_close_fn_t sync_close;
    eebadge_directory_publish_ops_t publish_ops;
} eebadge_directory_context_t;

typedef struct {
    eebadge_directory_context_t *directory;
    void *file;
    uint32_t expected_size;
    uint32_t next_offset;
    uint32_t read_offset;
    bool synced;
    bool read_offset_valid;
    /* Coalesce sub-MTU transfer writes into one filesystem-page write. */
    uint8_t write_buffer[4096U];
} eebadge_directory_blob_stream_t;

/* Read-only persistent handle for immutable published blobs. */
typedef struct {
    eebadge_directory_context_t *directory;
    void *file;
    uint32_t length;
    uint32_t next_offset;
    bool offset_valid;
} eebadge_directory_blob_reader_t;

/*
 * The caller serializes operations for each directory context. Immutable blob
 * publication remains no-replace across independent contexts: the destination
 * leaf itself is created with O_CREAT | O_EXCL, copied and made durable before
 * the staging source is removed.
 */
bool eebadge_directory_context_init(
    eebadge_directory_context_t *context, const char *base_path);
void eebadge_directory_context_set_publish_ops(
    eebadge_directory_context_t *context,
    const eebadge_directory_publish_ops_t *ops);
void eebadge_directory_context_set_sync_close(
    eebadge_directory_context_t *context,
    eebadge_directory_close_fn_t close_fn);
eebadge_blob_store_t eebadge_directory_blob_store(
    eebadge_directory_context_t *context);
bool eebadge_directory_blob_stream_open(
    eebadge_directory_blob_stream_t *stream,
    eebadge_directory_context_t *context,
    const char *key, uint32_t expected_size);
bool eebadge_directory_blob_stream_append(
    eebadge_directory_blob_stream_t *stream, uint32_t offset,
    const uint8_t *bytes, size_t length);
bool eebadge_directory_blob_stream_sync(
    eebadge_directory_blob_stream_t *stream);
bool eebadge_directory_blob_stream_read(
    eebadge_directory_blob_stream_t *stream, uint32_t offset,
    uint8_t *bytes, size_t length);
bool eebadge_directory_blob_stream_close(
    eebadge_directory_blob_stream_t *stream);
bool eebadge_directory_blob_reader_open(
    eebadge_directory_blob_reader_t *reader,
    eebadge_directory_context_t *context,
    const char *key, uint32_t length);
bool eebadge_directory_blob_reader_read(
    eebadge_directory_blob_reader_t *reader, uint32_t offset,
    uint8_t *bytes, size_t length);
bool eebadge_directory_blob_reader_close(
    eebadge_directory_blob_reader_t *reader);

#ifdef ESP_PLATFORM
typedef struct {
    eebadge_directory_context_t directory;
} eebadge_spiffs_context_t;

typedef enum {
    EEBADGE_SPIFFS_RECLAIM_SUCCEEDED = 0,
    EEBADGE_SPIFFS_RECLAIM_FULL,
    EEBADGE_SPIFFS_RECLAIM_IO,
} eebadge_spiffs_reclaim_result_t;

/*
 * Called immediately before and after each bounded GC target.  `completed`
 * is false for the pre-call notification and true after esp_spiffs_gc
 * returns; `succeeded` is meaningful only for the completed notification.
 */
typedef void (*eebadge_spiffs_reclaim_observer_t)(
    void *ctx, size_t target_bytes, bool completed, bool succeeded);

bool eebadge_spiffs_mount(
    eebadge_spiffs_context_t *context, const char *base_path,
    const char *partition_label);
/*
 * Reclaims only pages which SPIFFS has already marked deleted.  The target is
 * increased in bounded steps and the task yields after every GC call.  No
 * live namespace entry is unlinked by this operation.
 */
eebadge_spiffs_reclaim_result_t
eebadge_spiffs_reclaim_deleted_incrementally(
    eebadge_spiffs_context_t *context, size_t target_bytes,
    size_t step_bytes, eebadge_spiffs_reclaim_observer_t observer,
    void *observer_ctx);
bool eebadge_spiffs_unmount(eebadge_spiffs_context_t *context);
eebadge_blob_store_t eebadge_spiffs_blob_store(
    eebadge_spiffs_context_t *context);

typedef struct {
    void *handle;
    char namespace_name[EEBADGE_PERSISTED_KEY_MAX_CHARS + 1U];
} eebadge_nvs_context_t;

bool eebadge_nvs_open(eebadge_nvs_context_t *context, const char *name);
void eebadge_nvs_close(eebadge_nvs_context_t *context);
eebadge_kv_store_t eebadge_nvs_kv_store(eebadge_nvs_context_t *context);
#endif
