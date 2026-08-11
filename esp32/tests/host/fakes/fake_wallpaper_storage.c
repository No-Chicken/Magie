#include "fake_wallpaper_storage.h"

#include <assert.h>
#include <string.h>

static fake_wallpaper_blob_t *find_blob(
    fake_wallpaper_storage_t *storage, const char *key, bool create)
{
    fake_wallpaper_blob_t *free_slot = NULL;
    for (size_t index = 0U; index < FAKE_WALLPAPER_BLOB_LIMIT; ++index) {
        fake_wallpaper_blob_t *slot = &storage->blobs[index];
        if (slot->occupied && strcmp(slot->key, key) == 0) {
            return slot;
        }
        if (!slot->occupied && free_slot == NULL) {
            free_slot = slot;
        }
    }
    if (!create || free_slot == NULL || strlen(key) >= sizeof(free_slot->key)) {
        return NULL;
    }
    memset(free_slot, 0, sizeof(*free_slot));
    free_slot->occupied = true;
    memcpy(free_slot->key, key, strlen(key) + 1U);
    return free_slot;
}

static fake_wallpaper_kv_record_t *find_kv(
    fake_wallpaper_kv_record_t *records, const char *key, bool create)
{
    fake_wallpaper_kv_record_t *free_slot = NULL;
    for (size_t index = 0U; index < FAKE_WALLPAPER_KV_LIMIT; ++index) {
        fake_wallpaper_kv_record_t *slot = &records[index];
        if (slot->occupied && strcmp(slot->key, key) == 0) {
            return slot;
        }
        if (!slot->occupied && free_slot == NULL) {
            free_slot = slot;
        }
    }
    if (!create || free_slot == NULL || strlen(key) >= sizeof(free_slot->key)) {
        return NULL;
    }
    memset(free_slot, 0, sizeof(*free_slot));
    free_slot->occupied = true;
    memcpy(free_slot->key, key, strlen(key) + 1U);
    return free_slot;
}

static bool fail(fake_wallpaper_storage_t *storage,
                 fake_wallpaper_failure_t point)
{
    if (storage->failure_sequence_index <
        storage->failure_sequence_count) {
        if (storage->failure_sequence[
                storage->failure_sequence_index] != point) {
            return false;
        }
        storage->failure_sequence_index++;
        return true;
    }
    if (storage->failure != point) {
        return false;
    }
    storage->failure = FAKE_WALLPAPER_FAIL_NONE;
    return true;
}

static bool valid_kv_key(const char *key)
{
    return key != NULL && key[0] != '\0' &&
           strlen(key) <= EEBADGE_PERSISTED_KEY_MAX_CHARS;
}

static void remember_kv_key(
    fake_wallpaper_storage_t *storage, const char *key)
{
    memset(storage->last_kv_key, 0, sizeof(storage->last_kv_key));
    if (valid_kv_key(key)) {
        memcpy(storage->last_kv_key, key, strlen(key) + 1U);
    }
}

static bool blob_open(void *ctx, const char *key, uint32_t size)
{
    fake_wallpaper_storage_t *storage = ctx;
    storage->blob_backend_calls++;
    storage->blob_last_error = EEBADGE_STORAGE_ERROR_NONE;
    if (fail(storage, FAKE_WALLPAPER_FAIL_OPEN_FULL)) {
    storage->blob_last_error = EEBADGE_STORAGE_ERROR_FULL;
        return false;
    }
    fake_wallpaper_blob_t *blob = find_blob(storage, key, true);
    if (blob == NULL || size > sizeof(blob->bytes)) {
    storage->blob_last_error = EEBADGE_STORAGE_ERROR_IO;
        return false;
    }
    blob->length = 0U;
    blob->stored_length = 0U;
    blob->durable = false;
    blob->zero_padded = false;
    return true;
}

static bool blob_append(void *ctx, const char *key, uint32_t offset,
                        const uint8_t *bytes, size_t length)
{
    fake_wallpaper_storage_t *storage = ctx;
    storage->blob_backend_calls++;
    storage->blob_last_error = EEBADGE_STORAGE_ERROR_NONE;
    if (fail(storage, FAKE_WALLPAPER_FAIL_APPEND_FULL)) {
    storage->blob_last_error = EEBADGE_STORAGE_ERROR_FULL;
        return false;
    }
    fake_wallpaper_blob_t *blob = find_blob(storage, key, false);
    if (blob == NULL || blob->zero_padded || offset != blob->length ||
        length > sizeof(blob->bytes) - blob->stored_length) {
    storage->blob_last_error = EEBADGE_STORAGE_ERROR_IO;
        return false;
    }
    memcpy(&blob->bytes[blob->stored_length], bytes, length);
    blob->length += length;
    blob->stored_length += length;
    return true;
}

static bool blob_read(void *ctx, const char *key, uint32_t offset,
                      uint8_t *bytes, size_t length)
{
    fake_wallpaper_storage_t *storage = ctx;
    storage->blob_backend_calls++;
    if (fail(storage, FAKE_WALLPAPER_FAIL_DIGEST_READ)) {
        return false;
    }
    fake_wallpaper_blob_t *blob = find_blob(storage, key, false);
    if (blob == NULL || offset > blob->length ||
        length > blob->length - offset) {
        return false;
    }
    if (!blob->zero_padded) {
        memcpy(bytes, &blob->bytes[offset], length);
    } else {
        memset(bytes, 0, length);
        if (offset < blob->stored_length) {
            size_t stored = blob->stored_length - offset;
            if (stored > length) {
                stored = length;
            }
            memcpy(bytes, &blob->bytes[offset], stored);
        }
    }
    return true;
}

static bool blob_sync(void *ctx, const char *key)
{
    fake_wallpaper_storage_t *storage = ctx;
    storage->blob_backend_calls++;
    storage->blob_last_error = EEBADGE_STORAGE_ERROR_NONE;
    if (fail(storage, FAKE_WALLPAPER_FAIL_SYNC_FULL)) {
    storage->blob_last_error = EEBADGE_STORAGE_ERROR_FULL;
        return false;
    }
    fake_wallpaper_blob_t *blob = find_blob(storage, key, false);
    if (blob == NULL || fail(storage, FAKE_WALLPAPER_FAIL_STAGING_SYNC)) {
    storage->blob_last_error = EEBADGE_STORAGE_ERROR_IO;
        return false;
    }
    blob->durable = true;
    return true;
}

static bool blob_rename(void *ctx, const char *from, const char *to)
{
    fake_wallpaper_storage_t *storage = ctx;
    storage->blob_backend_calls++;
    storage->blob_last_error = EEBADGE_STORAGE_ERROR_NONE;
    if (fail(storage, FAKE_WALLPAPER_FAIL_ADOPT_FULL)) {
    storage->blob_last_error = EEBADGE_STORAGE_ERROR_FULL;
        return false;
    }
    if (fail(storage, FAKE_WALLPAPER_FAIL_IMMUTABLE_RENAME)) {
    storage->blob_last_error = EEBADGE_STORAGE_ERROR_IO;
        return false;
    }
    fake_wallpaper_blob_t *source = find_blob(storage, from, false);
    if (source == NULL || strlen(to) >= sizeof(source->key) ||
        find_blob(storage, to, false) != NULL) {
    storage->blob_last_error = EEBADGE_STORAGE_ERROR_IO;
        return false;
    }
    if (fail(storage, FAKE_WALLPAPER_FAIL_IMMUTABLE_PARTIAL)) {
        fake_wallpaper_blob_t *target = find_blob(storage, to, true);
        if (target != NULL) {
            target->bytes[0] = source->bytes[0];
            target->length = source->length == 0U ? 0U : 1U;
            target->stored_length = target->length;
            target->durable = false;
            target->zero_padded = false;
        }
    storage->blob_last_error = EEBADGE_STORAGE_ERROR_IO;
        return false;
    }
    if (fail(storage, FAKE_WALLPAPER_FAIL_IMMUTABLE_SOURCE_DELETE)) {
        fake_wallpaper_blob_t *target = find_blob(storage, to, true);
        if (target != NULL) {
            memcpy(
                target->bytes, source->bytes, source->stored_length);
            target->length = source->length;
            target->stored_length = source->stored_length;
            target->durable = true;
            target->zero_padded = source->zero_padded;
        }
    storage->blob_last_error = EEBADGE_STORAGE_ERROR_IO;
        return false;
    }
    memset(source->key, 0, sizeof(source->key));
    memcpy(source->key, to, strlen(to) + 1U);
    return true;
}

static bool blob_remove(void *ctx, const char *key)
{
    fake_wallpaper_storage_t *storage = ctx;
    storage->blob_backend_calls++;
    if (fail(storage, FAKE_WALLPAPER_FAIL_EVICTED_DELETE)) {
        return false;
    }
    fake_wallpaper_blob_t *blob = find_blob(storage, key, false);
    if (blob == NULL) {
        return true;
    }
    memset(blob, 0, sizeof(*blob));
    return true;
}

static bool blob_list(
    void *ctx, eebadge_blob_visitor_t visitor, void *visitor_ctx)
{
    fake_wallpaper_storage_t *storage = ctx;
    storage->blob_backend_calls++;
    if (fail(storage, FAKE_WALLPAPER_FAIL_LIST)) {
        return false;
    }
    if (storage->failure == FAKE_WALLPAPER_FAIL_SECOND_LIST) {
        storage->failure_list_calls++;
        if (storage->failure_list_calls == 2U) {
            storage->failure = FAKE_WALLPAPER_FAIL_NONE;
            return false;
        }
    }
    if (visitor == NULL) {
        return false;
    }
    for (size_t index = 0U; index < FAKE_WALLPAPER_BLOB_LIMIT; ++index) {
        const fake_wallpaper_blob_t *blob = &storage->blobs[index];
        if (blob->occupied &&
            !visitor(visitor_ctx, blob->key, (uint32_t)blob->length)) {
            return false;
        }
    }
    return true;
}

static bool blob_space(void *ctx, eebadge_blob_space_t *space)
{
    fake_wallpaper_storage_t *storage = ctx;
    if (space == NULL || storage->total_bytes == 0U) {
    storage->blob_last_error = EEBADGE_STORAGE_ERROR_IO;
        return false;
    }
    uint64_t used = 0U;
    for (size_t index = 0U; index < FAKE_WALLPAPER_BLOB_LIMIT; ++index) {
        if (storage->blobs[index].occupied) {
            used += storage->blobs[index].length;
        }
    }
    *space = (eebadge_blob_space_t){
        .total_bytes = storage->total_bytes,
        .used_bytes = used,
    };
    storage->blob_last_error = EEBADGE_STORAGE_ERROR_NONE;
    return true;
}

static eebadge_blob_last_error_t blob_last_error(void *ctx)
{
    return ((fake_wallpaper_storage_t *)ctx)->blob_last_error;
}

static eebadge_kv_probe_result_t kv_probe(void *ctx, const char *key)
{
    fake_wallpaper_storage_t *storage = ctx;
    storage->kv_backend_calls++;
    if (!storage->kv_open || !valid_kv_key(key) ||
        fail(storage, FAKE_WALLPAPER_FAIL_KV_PROBE)) {
        return EEBADGE_PROBE_ERROR;
    }
    remember_kv_key(storage, key);
    return find_kv(storage->working, key, false) != NULL
               ? EEBADGE_PROBE_PRESENT : EEBADGE_PROBE_ABSENT;
}

static bool kv_get(void *ctx, const char *key, void *value, size_t *length)
{
    fake_wallpaper_storage_t *storage = ctx;
    storage->kv_backend_calls++;
    if (!storage->kv_open || !valid_kv_key(key)) {
        return false;
    }
    remember_kv_key(storage, key);
    if (storage->kv_set_pending &&
        fail(storage, FAKE_WALLPAPER_FAIL_MANIFEST_READBACK)) {
        return false;
    }
    fake_wallpaper_kv_record_t *record = find_kv(storage->working, key, false);
    if (record == NULL || length == NULL) {
        return false;
    }
    if (value == NULL || *length < record->length) {
        *length = record->length;
        return false;
    }
    memcpy(value, record->bytes, record->length);
    *length = record->length;
    return true;
}

static bool kv_set(void *ctx, const char *key,
                   const void *value, size_t length)
{
    fake_wallpaper_storage_t *storage = ctx;
    storage->kv_backend_calls++;
    if (!storage->kv_open || !valid_kv_key(key)) {
        return false;
    }
    remember_kv_key(storage, key);
    if (fail(storage, FAKE_WALLPAPER_FAIL_MANIFEST_WRITE)) {
        return false;
    }
    fake_wallpaper_kv_record_t *record =
        find_kv(storage->working, key, true);
    if (record == NULL || length > sizeof(record->bytes)) {
        return false;
    }
    memcpy(record->bytes, value, length);
    record->length = length;
    storage->kv_set_pending = true;
    return true;
}

static bool kv_erase(void *ctx, const char *key)
{
    fake_wallpaper_storage_t *storage = ctx;
    storage->kv_backend_calls++;
    if (!storage->kv_open || !valid_kv_key(key)) {
        return false;
    }
    remember_kv_key(storage, key);
    fake_wallpaper_kv_record_t *record =
        find_kv(storage->working, key, false);
    if (record != NULL) {
        memset(record, 0, sizeof(*record));
    }
    return true;
}

static bool kv_commit(void *ctx)
{
    fake_wallpaper_storage_t *storage = ctx;
    storage->kv_backend_calls++;
    if (!storage->kv_open) {
        return false;
    }
    if (fail(storage, FAKE_WALLPAPER_FAIL_PUBLISH)) {
        return false;
    }
    memcpy(storage->persisted, storage->working, sizeof(storage->persisted));
    storage->kv_set_pending = false;
    return true;
}

static bool kv_discard_pending(void *ctx)
{
    fake_wallpaper_storage_t *storage = ctx;
    storage->kv_backend_calls++;
    storage->discard_calls++;
    storage->kv_open = false;
    if (fail(storage, FAKE_WALLPAPER_FAIL_DISCARD_REOPEN)) {
        return false;
    }
    memcpy(storage->working, storage->persisted, sizeof(storage->working));
    storage->kv_set_pending = false;
    storage->kv_open = true;
    return true;
}

void fake_wallpaper_storage_init(fake_wallpaper_storage_t *storage)
{
    memset(storage, 0, sizeof(*storage));
    storage->kv_open = true;
    storage->total_bytes = UINT64_C(7) * 1024U * 1024U;
}

void fake_wallpaper_storage_set_geometry(
    fake_wallpaper_storage_t *storage, uint64_t total_bytes)
{
    storage->total_bytes = total_bytes;
}

eebadge_blob_store_t fake_wallpaper_blob_store(
    fake_wallpaper_storage_t *storage)
{
    eebadge_blob_store_t store = {
        .open_staging = blob_open,
        .append = blob_append,
        .read = blob_read,
        .sync = blob_sync,
        .rename = blob_rename,
        .adopt = blob_rename,
        .remove = blob_remove,
        .list = blob_list,
        .space = blob_space,
        .last_error = blob_last_error,
        .directory = "/wallpapers",
        .ctx = storage,
    };
    return store;
}

eebadge_kv_store_t fake_wallpaper_kv_store(
    fake_wallpaper_storage_t *storage)
{
    eebadge_kv_store_t store = {
        .probe = kv_probe,
        .get = kv_get,
        .set = kv_set,
        .erase = kv_erase,
        .commit = kv_commit,
        .discard_pending = kv_discard_pending,
        .ctx = storage,
    };
    return store;
}

void fake_wallpaper_storage_fail_once(
    fake_wallpaper_storage_t *storage, fake_wallpaper_failure_t failure)
{
    storage->failure = failure;
    storage->failure_sequence_count = 0U;
    storage->failure_sequence_index = 0U;
    storage->failure_list_calls = 0U;
}

void fake_wallpaper_storage_fail_sequence(
    fake_wallpaper_storage_t *storage,
    const fake_wallpaper_failure_t *failures, size_t count)
{
    assert(count <= FAKE_WALLPAPER_FAILURE_SEQUENCE_LIMIT);
    storage->failure = FAKE_WALLPAPER_FAIL_NONE;
    memset(
        storage->failure_sequence, 0,
        sizeof(storage->failure_sequence));
    if (count > 0U) {
        memcpy(
            storage->failure_sequence, failures,
            count * sizeof(failures[0]));
    }
    storage->failure_sequence_count = count;
    storage->failure_sequence_index = 0U;
    storage->failure_list_calls = 0U;
}

void fake_wallpaper_storage_reboot(fake_wallpaper_storage_t *storage)
{
    for (size_t index = 0U; index < FAKE_WALLPAPER_BLOB_LIMIT; ++index) {
        if (storage->blobs[index].occupied &&
            !storage->blobs[index].durable) {
            memset(&storage->blobs[index], 0, sizeof(storage->blobs[index]));
        }
    }
    memcpy(storage->working, storage->persisted, sizeof(storage->working));
    storage->failure = FAKE_WALLPAPER_FAIL_NONE;
    storage->failure_sequence_count = 0U;
    storage->failure_sequence_index = 0U;
    storage->kv_set_pending = false;
    storage->kv_open = true;
}

bool fake_wallpaper_storage_blob_exists(
    const fake_wallpaper_storage_t *storage, const char *key)
{
    for (size_t index = 0U; index < FAKE_WALLPAPER_BLOB_LIMIT; ++index) {
        if (storage->blobs[index].occupied &&
            strcmp(storage->blobs[index].key, key) == 0) {
            return true;
        }
    }
    return false;
}

bool fake_wallpaper_storage_remove_blob(
    fake_wallpaper_storage_t *storage, const char *key)
{
    fake_wallpaper_blob_t *blob = find_blob(storage, key, false);
    if (blob == NULL) {
        return false;
    }
    memset(blob, 0, sizeof(*blob));
    return true;
}

bool fake_wallpaper_storage_corrupt_manifest(
    fake_wallpaper_storage_t *storage, unsigned slot, size_t offset)
{
    static const char *const keys[] = {"wp_manifest_0", "wp_manifest_1"};
    if (slot >= sizeof(keys) / sizeof(keys[0])) {
        return false;
    }
    fake_wallpaper_kv_record_t *record =
        find_kv(storage->persisted, keys[slot], false);
    if (record == NULL || offset >= record->length) {
        return false;
    }
    record->bytes[offset] ^= UINT8_C(0x5a);
    memcpy(storage->working, storage->persisted, sizeof(storage->working));
    return true;
}

bool fake_wallpaper_storage_put_blob(
    fake_wallpaper_storage_t *storage, const char *key,
    const uint8_t *bytes, size_t length)
{
    fake_wallpaper_blob_t *blob = find_blob(storage, key, true);
    if (blob == NULL || length > sizeof(blob->bytes)) {
        return false;
    }
    memcpy(blob->bytes, bytes, length);
    blob->length = length;
    blob->stored_length = length;
    blob->durable = true;
    blob->zero_padded = false;
    return true;
}

bool fake_wallpaper_storage_stage_zero_padded_blob(
    fake_wallpaper_storage_t *storage, const char *key,
    const uint8_t *prefix, size_t prefix_length, size_t logical_length)
{
    fake_wallpaper_blob_t *blob = find_blob(storage, key, true);
    if (blob == NULL || prefix == NULL || prefix_length == 0U ||
        prefix_length > sizeof(blob->bytes) ||
        logical_length < prefix_length) {
        return false;
    }
    memcpy(blob->bytes, prefix, prefix_length);
    blob->stored_length = prefix_length;
    blob->length = logical_length;
    blob->durable = false;
    blob->zero_padded = true;
    return true;
}

bool fake_wallpaper_storage_resize_blob(
    fake_wallpaper_storage_t *storage, const char *key, size_t length)
{
    fake_wallpaper_blob_t *blob = find_blob(storage, key, false);
    if (blob == NULL || (!blob->zero_padded &&
                         length > sizeof(blob->bytes))) {
        return false;
    }
    if (!blob->zero_padded && length > blob->length) {
        memset(&blob->bytes[blob->length], 0xa5, length - blob->length);
    }
    if (blob->zero_padded && length < blob->stored_length) {
        blob->stored_length = length;
    }
    blob->length = length;
    return true;
}

bool fake_wallpaper_storage_corrupt_blob(
    fake_wallpaper_storage_t *storage, const char *key, size_t offset)
{
    fake_wallpaper_blob_t *blob = find_blob(storage, key, false);
    if (blob == NULL || offset >= blob->length ||
        (blob->zero_padded && offset >= blob->stored_length)) {
        return false;
    }
    blob->bytes[offset] ^= UINT8_C(0x5a);
    return true;
}

bool fake_wallpaper_storage_set_manifest(
    fake_wallpaper_storage_t *storage, unsigned slot,
    const uint8_t *bytes, size_t length)
{
    static const char *const keys[] = {"wp_manifest_0", "wp_manifest_1"};
    if (slot >= 2U || length > FAKE_WALLPAPER_KV_BYTES) {
        return false;
    }
    fake_wallpaper_kv_record_t *persisted =
        find_kv(storage->persisted, keys[slot], true);
    fake_wallpaper_kv_record_t *working =
        find_kv(storage->working, keys[slot], true);
    if (persisted == NULL || working == NULL) {
        return false;
    }
    memcpy(persisted->bytes, bytes, length);
    persisted->length = length;
    memcpy(working->bytes, bytes, length);
    working->length = length;
    return true;
}
